#include "drop_markers_native.hpp"

#include "d3d12_imgui_host.hpp"
#include "native_automap_poi.hpp"
#include "ui_localization.hpp"

#include <imgui.h>

#include <RuffnecKk/localization.hpp>

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <map>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

namespace RuffnecKk::MapSense {
namespace {

// Client surfaces, RVAs of the captured D2RLoader 1.4.1 image. Every one is
// fingerprinted at load; a mismatch turns the feature off.
constexpr std::uintptr_t GetLocalDataContextRva = 0x08B2D0;
constexpr std::uintptr_t GetLocalPlayerRva = 0x09A480;
constexpr std::uintptr_t GetUnitClientXRva = 0x34AF60;
constexpr std::uintptr_t GetUnitClientYRva = 0x34AFB0;
constexpr std::uintptr_t ClientUnitHashTableRva = 0x2A23910;
constexpr std::uintptr_t ClientUnitHashTableWitnessRva = 0x09A5D0;
// Pillar (#1172), proved in #1169 (notes/DROP-MARKERS-PILLAR-OVERLAY.md):
// CLIENT_UnitAttachOverlay(unit, overlayId, type, seedShift, a5, a6, a7),
// CLIENT_UnitRemoveOverlayNode(unit, node), CLIENT_GetUnitGfx(unit).
constexpr std::uintptr_t AttachOverlayRva = 0x150280;
constexpr std::uintptr_t RemoveOverlayNodeRva = 0x155CB0;
constexpr std::uintptr_t GetUnitGfxRva = 0x09A600;
// The graphics-mode query: `[rip+disp] ? byte [+0xB9] : fallback`, true in
// HD. 197 client callers; PD2R's legacy point buttons find the same routine
// by signature. It sits at 0x845810 in the captured image and at 0x846210 in
// the slot runtime of #1172 (same bytes, the block moved with its targets),
// so it is found by a unique scan of the executable sections, not by RVA.
constexpr std::uintptr_t IsHdGraphicsCapturedRva = 0x845810;

constexpr std::size_t UnitGfxOffset = 0x78;
constexpr std::size_t GfxOverlayListOffset = 0x440;
constexpr std::size_t OverlayNodeTypeOffset = 0x00;
constexpr std::size_t OverlayNodeIdOffset = 0x04;
constexpr std::size_t OverlayNodeNextOffset = 0xB0;
constexpr std::size_t MaximumNodesPerList = 256U;
// overlay.txt row 182 (horadric_light, "HoradricLightBeam"), attached as a
// looping overlay (type 3), as a state's overlay column is.
constexpr std::int32_t PillarOverlayId = 182;
constexpr std::int32_t PillarOverlayType = 3;
// Item class ids the pillar flags cover; a larger id gets no pillar.
constexpr std::size_t PillarClassCapacity = 8'192U;
constexpr std::size_t MaximumPillarEventsPerPass = 64U;

constexpr std::size_t UnitTypeOffset = 0x00;
constexpr std::size_t UnitClassOffset = 0x04;
constexpr std::size_t UnitIdOffset = 0x08;
constexpr std::size_t UnitModeOffset = 0x0C;
// The item data of an item unit (#1173): its quality and the row of its unique
// or set table, as Advanced Item Tooltips reads them on the same image.
constexpr std::size_t UnitItemDataOffset = 0x10;
constexpr std::size_t ItemDataQualityOffset = 0x00;
constexpr std::size_t ItemDataFileIndexOffset = 0x34;
constexpr std::uint32_t QualitySet = 5U;
constexpr std::uint32_t QualityUnique = 7U;
// Rows of the unique and set tables the pillar flags cover.
constexpr std::size_t PillarFileCapacity = 8'192U;
constexpr std::size_t UnitHashNextOffset = 0x158;
constexpr std::uint32_t UnitTypeItem = 4U;
constexpr std::size_t UnitHashBucketCount = 128U;
constexpr std::size_t UnitHashTypeStride = UnitHashBucketCount * sizeof(void*);
constexpr std::size_t MaximumUnitsPerWalk = 4'096U;

// Item modes (D2 item mode ids). 3 is on the ground. A monster's drop may
// start in the dropping mode (5), so that mode counts as neither.
constexpr std::uint32_t ItemModeStored = 0U;
constexpr std::uint32_t ItemModeEquipped = 1U;
constexpr std::uint32_t ItemModeInBelt = 2U;
constexpr std::uint32_t ItemModeOnGround = 3U;
constexpr std::uint32_t ItemModeCursor = 4U;
constexpr std::uint32_t ItemModeSocketed = 6U;

// How far from the player a ground item counts as "near", in subtiles.
constexpr std::int32_t NearSubtiles = 50;
constexpr DWORD PumpPeriodMilliseconds = 200U;

using GetLocalDataContextFn = std::int32_t(__fastcall*)() noexcept;
using GetLocalPlayerFn = void*(__fastcall*)(std::int32_t) noexcept;
using GetCoordinateFn = std::int32_t(__fastcall*)(void*) noexcept;
using AttachOverlayFn = void(__fastcall*)(
    void* unit, std::int32_t overlayId, std::int32_t type, std::int32_t seedShift,
    std::int32_t a5, std::int32_t a6, std::int32_t a7) noexcept;
using RemoveOverlayNodeFn = void(__fastcall*)(void* unit, void* node) noexcept;
using IsHdGraphicsFn = bool(__fastcall*)() noexcept;

struct Sighting final {
    std::uint32_t unitId{};
    std::uint32_t classId{};
    std::uint32_t mode{};
    std::int32_t clientX{};
    std::int32_t clientY{};
    std::uint32_t quality{};
    std::uint32_t fileIndex{};
};

// One announceable item of the catalogue with its ticks. A unique or set item
// is announced by its rarity and base, or by its own name when "Name items
// before identification" is on (#1174).
struct Entry final {
    std::string key{};
    std::string code{};
    std::string baseName{};
    std::string itemName{};
    DropRowKind kind{};
    bool chatLine{};
    bool popup{};
    bool pillar{};
};

// Runes and other misc items by item class id; uniques and sets by the row of
// their table. Every catalogue item has an entry, ticked or not, so an item
// seen before it was ticked is never announced late.
struct Entries final {
    std::unordered_map<std::uint32_t, Entry> classes{};
    std::unordered_map<std::uint32_t, Entry> uniques{};
    std::unordered_map<std::uint32_t, Entry> sets{};
};

// Pillar ticks readable inside the SEH-guarded walk.
struct PillarFlags final {
    std::array<std::uint8_t, PillarClassCapacity> classes{};
    std::array<std::uint8_t, PillarFileCapacity> uniques{};
    std::array<std::uint8_t, PillarFileCapacity> sets{};
};

struct PillarEvent final {
    std::uint32_t unitId{};
    std::uint32_t classId{};
    std::uint32_t mode{};
    std::uint32_t quality{};
    std::uint32_t fileIndex{};
    DropPillarAction action{};
    bool done{};
    bool noGfx{};
};

struct PillarPass final {
    std::uint32_t groundWithPillar{};
    std::uint32_t offGroundWithPillar{};
    std::size_t eventCount{};
    PillarEvent events[MaximumPillarEventsPerPass]{};
};

const D2RL::PluginContext* Context{};
const D2RL::ThreadService* Threads{};
std::uint8_t* Base{};
bool NativeReady{};
GetLocalDataContextFn GetLocalDataContext{};
GetLocalPlayerFn GetLocalPlayer{};
GetCoordinateFn GetUnitClientX{};
GetCoordinateFn GetUnitClientY{};
D2RL::ChatCommands::PostLocalLineFn PostLocalLine{};
AttachOverlayFn AttachOverlay{};
RemoveOverlayNodeFn RemoveOverlayNode{};
IsHdGraphicsFn IsHdGraphics{};
bool PillarRoutinesVerified{};
std::shared_ptr<const PillarFlags> PillarTicks;
// The availability the last pass logged, so a change logs once.
std::optional<DropPillarAvailability> LoggedPillarAvailability;
std::uint32_t LoggedGroundWithPillar{};
std::uint32_t LoggedOffGroundWithPillar{};
PTP_TIMER PumpTimer{};
std::atomic_bool Active{};
std::atomic_bool TickQueued{};
std::atomic_bool Shutdown{};

std::mutex StateMutex;
DropAnnouncementPolicy Policy;
std::shared_ptr<const Entries> Catalogue;
std::shared_ptr<const std::vector<DropRow>> Rows;
DropsOptions CurrentDrops;
// The switch state the last publish logged, so a change logs once.
std::optional<bool> LoggedNameItems;
std::optional<bool> LoggedEnabled;
std::atomic_bool ResetRequested{};

struct Popup final {
    std::string text;
    DropColour colour;
    std::chrono::steady_clock::time_point shown;
    bool drawnLogged{};
};
std::mutex PopupMutex;
std::deque<Popup> Popups;
std::string ChatPathReason;

template <typename T>
auto Read(const void* address, std::size_t offset) noexcept -> T {
    T value{};
    std::memcpy(&value, static_cast<const std::uint8_t*>(address) + offset,
                sizeof(T));
    return value;
}

void Log(void (*sink)(const D2RL::PluginContext*, const char*), const char* text) {
    if (Context != nullptr) sink(Context, text);
}

// The quality and unique or set row of an item unit; zero when it has no item
// data. Reads only: callable inside a guarded walk.
void ReadItemIdentity(
        void* unit, std::uint32_t& quality, std::uint32_t& fileIndex) noexcept {
    quality = 0U;
    fileIndex = 0U;
    void* const data = Read<void*>(unit, UnitItemDataOffset);
    if (data == nullptr) return;
    quality = Read<std::uint32_t>(data, ItemDataQualityOffset);
    fileIndex = Read<std::uint32_t>(data, ItemDataFileIndexOffset);
}

// Collects every item unit of the client table. No C++ object with a
// destructor lives in this frame, so structured exception handling is safe.
auto WalkItems(Sighting* out, std::size_t capacity, std::size_t& count) noexcept
        -> bool {
    __try {
        auto** const buckets = reinterpret_cast<void**>(
            Base + ClientUnitHashTableRva
            + static_cast<std::size_t>(UnitTypeItem) * UnitHashTypeStride);
        std::size_t visited = 0;
        for (std::size_t bucket = 0; bucket < UnitHashBucketCount; ++bucket) {
            for (void* unit = buckets[bucket];
                 unit != nullptr && visited < MaximumUnitsPerWalk; ++visited) {
                void* const next = Read<void*>(unit, UnitHashNextOffset);
                if (Read<std::uint32_t>(unit, UnitTypeOffset) == UnitTypeItem
                    && count < capacity) {
                    auto& sighting = out[count++];
                    sighting.unitId = Read<std::uint32_t>(unit, UnitIdOffset);
                    sighting.classId = Read<std::uint32_t>(unit, UnitClassOffset);
                    sighting.mode = Read<std::uint32_t>(unit, UnitModeOffset);
                    sighting.clientX = 0;
                    sighting.clientY = 0;
                    ReadItemIdentity(unit, sighting.quality, sighting.fileIndex);
                    if (sighting.mode == ItemModeOnGround) {
                        sighting.clientX = GetUnitClientX(unit);
                        sighting.clientY = GetUnitClientY(unit);
                    }
                }
                if (next == unit) break;
                unit = next;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

auto ReadLocalPlayerPosition(std::int32_t& x, std::int32_t& y) noexcept -> bool {
    __try {
        const auto context = GetLocalDataContext();
        if (context < 0 || context >= 8) return false;
        void* const player = GetLocalPlayer(context);
        if (player == nullptr) return false;
        x = GetUnitClientX(player);
        y = GetUnitClientY(player);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The graphics mode, false when the query faults.
auto QueryHdGraphics(IsHdGraphicsFn query, bool& hd) noexcept -> bool {
    __try {
        hd = query();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

auto CurrentPillarAvailability() noexcept -> DropPillarAvailability {
    const auto query = IsHdGraphics;
    if (!PillarRoutinesVerified || query == nullptr) {
        return DropPillarAvailability::RoutineUnverified;
    }
    auto hd = false;
    if (!QueryHdGraphics(query, hd)) {
        return DropPillarAvailability::RoutineUnverified;
    }
    return ResolveDropPillarAvailability(true, hd);
}

// The item's own pillar node (type 3, overlay 182), read live from its overlay
// list; null when it has none or no gfx.
auto FindPillarNode(void* unit) noexcept -> void* {
    void* const gfx = Read<void*>(unit, UnitGfxOffset);
    if (gfx == nullptr) return nullptr;
    void* node = Read<void*>(gfx, GfxOverlayListOffset);
    for (std::size_t count = 0;
         node != nullptr && count < MaximumNodesPerList; ++count) {
        if (Read<std::int32_t>(node, OverlayNodeTypeOffset) == PillarOverlayType
            && Read<std::int32_t>(node, OverlayNodeIdOffset) == PillarOverlayId) {
            return node;
        }
        node = Read<void*>(node, OverlayNodeNextOffset);
    }
    return nullptr;
}

// Attaches or removes the beam on every item of the client table, as
// PlanDropPillar says. No pointer survives the pass: a node freed with its
// unit is never seen again, so nothing is removed twice. No C++ object with a
// destructor lives in this frame.
auto ApplyPillars(
        const PillarFlags* flags,
        DropPillarAvailability availability,
        PillarPass& pass) noexcept -> bool {
    __try {
        auto** const buckets = reinterpret_cast<void**>(
            Base + ClientUnitHashTableRva
            + static_cast<std::size_t>(UnitTypeItem) * UnitHashTypeStride);
        std::size_t visited = 0;
        for (std::size_t bucket = 0; bucket < UnitHashBucketCount; ++bucket) {
            for (void* unit = buckets[bucket];
                 unit != nullptr && visited < MaximumUnitsPerWalk; ++visited) {
                void* const next = Read<void*>(unit, UnitHashNextOffset);
                if (Read<std::uint32_t>(unit, UnitTypeOffset) == UnitTypeItem) {
                    const auto classId = Read<std::uint32_t>(unit, UnitClassOffset);
                    const auto mode = Read<std::uint32_t>(unit, UnitModeOffset);
                    const auto onGround = mode == ItemModeOnGround;
                    std::uint32_t quality = 0U;
                    std::uint32_t fileIndex = 0U;
                    ReadItemIdentity(unit, quality, fileIndex);
                    auto ticked = false;
                    if (flags != nullptr) {
                        if (quality == QualityUnique) {
                            ticked = fileIndex < PillarFileCapacity
                                && flags->uniques[fileIndex] != 0U;
                        } else if (quality == QualitySet) {
                            ticked = fileIndex < PillarFileCapacity
                                && flags->sets[fileIndex] != 0U;
                        } else {
                            ticked = classId < PillarClassCapacity
                                && flags->classes[classId] != 0U;
                        }
                    }
                    void* node = FindPillarNode(unit);
                    const auto action = PlanDropPillar(
                        onGround, ticked, availability, node != nullptr);
                    if (action != DropPillarAction::Keep
                        && pass.eventCount < MaximumPillarEventsPerPass) {
                        auto& event = pass.events[pass.eventCount++];
                        event.unitId = Read<std::uint32_t>(unit, UnitIdOffset);
                        event.classId = classId;
                        event.mode = mode;
                        event.quality = quality;
                        event.fileIndex = fileIndex;
                        event.action = action;
                        if (action == DropPillarAction::Attach) {
                            // CLIENT_UnitAttachOverlay reads gfx unchecked.
                            if (Read<void*>(unit, UnitGfxOffset) == nullptr) {
                                event.noGfx = true;
                            } else {
                                AttachOverlay(unit, PillarOverlayId,
                                              PillarOverlayType, 0, 0, 0, 0);
                                node = FindPillarNode(unit);
                                event.done = node != nullptr;
                            }
                        } else {
                            RemoveOverlayNode(unit, node);
                            node = FindPillarNode(unit);
                            event.done = node == nullptr;
                        }
                    }
                    if (node != nullptr) {
                        if (onGround) ++pass.groundWithPillar;
                        else ++pass.offGroundWithPillar;
                    }
                }
                if (next == unit) break;
                unit = next;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void PushPopup(const std::string& text, DropColour colour) {
    std::scoped_lock lock(PopupMutex);
    Popups.push_back({text, colour, std::chrono::steady_clock::now(), false});
    while (Popups.size() > DropPopupMaximumLines) Popups.pop_front();
}

struct Announcement final {
    std::string line;
    DropSignals signals;
    DropColour colour;
};

// What the item is called in lines and logs: the rune or misc item's own name,
// or the rarity and base of a unique or set item, or its own name when the
// "Name items before identification" switch is on.
auto EntryLabel(const Entry& entry, bool nameItems) -> std::string {
    return DropAnnouncementName(entry.kind, entry.baseName, entry.itemName,
                                nameItems, UiText(UiTextId::DropUniqueBase),
                                UiText(UiTextId::DropSetBase));
}

// The entry of a sighted item, or null when the item is not in the catalogue.
// A unique or set item is found by the row of its table, any other item by its
// class.
auto ResolveEntry(
        const Entries& entries,
        std::uint32_t classId,
        std::uint32_t quality,
        std::uint32_t fileIndex) -> const Entry* {
    const auto& map = quality == QualityUnique ? entries.uniques
        : quality == QualitySet ? entries.sets : entries.classes;
    const auto found = map.find(
        quality == QualityUnique || quality == QualitySet ? fileIndex : classId);
    return found == map.end() ? nullptr : &found->second;
}

// Writes the chat line and/or shows the pop-up. A chat line the loader
// refuses at run time falls back to the pop-up, shown once.
void Announce(const Announcement& announcement) {
    auto popup = announcement.signals.popup;
    if (announcement.signals.chatLine) {
        const auto posted = PostLocalLine != nullptr
            && PostLocalLine(Context, announcement.line.c_str())
                == D2RL::ChatCommands::Result::Success;
        if (!posted) popup = true;
    }
    if (popup) PushPopup(announcement.line, announcement.colour);
}

// One Pillar pass on the UI thread: logs an availability change once, applies
// the beams, logs each attach or remove and each change in the beam counts.
void RunPillarPass() {
    const auto availability = CurrentPillarAvailability();
    if (LoggedPillarAvailability != availability) {
        char line[224]{};
        if (availability == DropPillarAvailability::Available) {
            std::snprintf(line, sizeof(line),
                "MapSense drops: Pillar column on (HD graphics).");
            Log([](const D2RL::PluginContext* c, const char* t) { c->LogInfo(t); }, line);
        } else {
            std::snprintf(line, sizeof(line),
                "MapSense drops: Pillar column off (reason=%s): %s; chat lines and pop-ups keep working.",
                DropPillarAvailabilityName(availability),
                availability == DropPillarAvailability::LegacyGraphics
                    ? "legacy graphics, the beam is HD art"
                    : "the add-overlay routine was not found or failed verification");
            Log([](const D2RL::PluginContext* c, const char* t) { c->LogWarn(t); }, line);
        }
        LoggedPillarAvailability = availability;
    }
    if (!PillarRoutinesVerified) return;
    std::shared_ptr<const PillarFlags> flags;
    {
        std::scoped_lock lock(StateMutex);
        flags = PillarTicks;
    }
    PillarPass pass{};
    if (!ApplyPillars(flags.get(), availability, pass)) {
        Log([](const D2RL::PluginContext* c, const char* t) { c->LogWarn(t); },
            "MapSense drops: the pillar pass faulted; it retries on the next pass.");
        return;
    }
    for (std::size_t index = 0; index < pass.eventCount; ++index) {
        const auto& event = pass.events[index];
        std::string name = "item";
        std::string code = "-";
        {
            std::scoped_lock lock(StateMutex);
            if (Catalogue != nullptr) {
                if (const auto* const entry = ResolveEntry(
                        *Catalogue, event.classId, event.quality,
                        event.fileIndex)) {
                    name = EntryLabel(*entry, CurrentDrops.nameItems);
                    code = entry->code;
                }
            }
        }
        const char* verb = "attached";
        if (event.action == DropPillarAction::Attach) {
            verb = event.noGfx ? "attach skipped (no gfx)"
                : event.done ? "attached" : "attach refused";
        } else {
            verb = event.done ? "removed" : "remove failed";
        }
        const char* reason = event.action == DropPillarAction::Attach ? "ticked"
            : availability != DropPillarAvailability::Available
                ? DropPillarAvailabilityName(availability)
            : event.mode == ItemModeOnGround ? "unticked" : "off-ground";
        char line[256]{};
        std::snprintf(line, sizeof(line),
            "MapSense drops: pillar %s %s (code=%s unit=%u class=%u mode=%u reason=%s thread=%lu).",
            verb, name.c_str(), code.c_str(), event.unitId, event.classId,
            event.mode, reason, GetCurrentThreadId());
        Log([](const D2RL::PluginContext* c, const char* t) { c->LogInfo(t); }, line);
    }
    if (pass.groundWithPillar != LoggedGroundWithPillar
        || pass.offGroundWithPillar != LoggedOffGroundWithPillar) {
        char line[160]{};
        std::snprintf(line, sizeof(line),
            "MapSense drops: pillars ground=%u off_ground=%u (was ground=%u off_ground=%u).",
            pass.groundWithPillar, pass.offGroundWithPillar,
            LoggedGroundWithPillar, LoggedOffGroundWithPillar);
        Log([](const D2RL::PluginContext* c, const char* t) { c->LogInfo(t); }, line);
        LoggedGroundWithPillar = pass.groundWithPillar;
        LoggedOffGroundWithPillar = pass.offGroundWithPillar;
    }
}

void UiTick(const D2RL::PluginContext*, void*) noexcept {
    struct Reset final {
        ~Reset() { TickQueued.store(false, std::memory_order_release); }
    } reset;
    if (!NativeReady || !Active.load(std::memory_order_acquire)
        || Shutdown.load(std::memory_order_acquire)) {
        return;
    }
    try {
        std::shared_ptr<const Entries> entries;
        {
            std::scoped_lock lock(StateMutex);
            if (ResetRequested.exchange(false, std::memory_order_acq_rel)) {
                Policy.NewGame();
            }
            entries = Catalogue;
        }
        RunPillarPass();
        std::array<Sighting, MaximumUnitsPerWalk> sightings;
        std::size_t count = 0;
        if (!WalkItems(sightings.data(), sightings.size(), count)) return;
        std::int32_t playerX = 0;
        std::int32_t playerY = 0;
        const auto havePlayer = ReadLocalPlayerPosition(playerX, playerY);

        std::vector<Announcement> announcements;
        const auto pattern = UiText(UiTextId::DropDroppedLine);
        const auto chatPathAvailable = PostLocalLine != nullptr;
        {
            std::scoped_lock lock(StateMutex);
            const auto nameItems = CurrentDrops.nameItems;
            for (std::size_t index = 0; index < count; ++index) {
                const auto& sighting = sightings[index];
                if (sighting.mode == ItemModeStored
                    || sighting.mode == ItemModeEquipped
                    || sighting.mode == ItemModeInBelt
                    || sighting.mode == ItemModeCursor
                    || sighting.mode == ItemModeSocketed) {
                    Policy.ObserveCarried(sighting.unitId);
                    continue;
                }
                if (sighting.mode != ItemModeOnGround || !havePlayer) continue;
                if (entries == nullptr) continue;
                const auto* const entry = ResolveEntry(
                    *entries, sighting.classId, sighting.quality,
                    sighting.fileIndex);
                // Items outside the catalogue (plain weapons, armor, an
                // unlisted unique) are not tracked.
                if (entry == nullptr) continue;
                const auto isNear = AutomapPoiWithinSubtileDistance(
                    playerX, playerY, sighting.clientX, sighting.clientY,
                    NearSubtiles);
                // An item ticked for its light beam alone is recorded as seen
                // but not announced.
                const auto announceTicked = entry->chatLine || entry->popup;
                if (Policy.ObserveGround(sighting.unitId, isNear, announceTicked)) {
                    const auto signals = SelectDropSignals(
                        entry->chatLine, entry->popup, chatPathAvailable);
                    const auto label = EntryLabel(*entry, nameItems);
                    announcements.push_back(
                        {FormatDropLine(pattern, label), signals,
                         DropRowColour(entry->kind)});
                    char log[256]{};
                    std::snprintf(log, sizeof(log),
                        "MapSense drops: sighted key=%s quality=%u file=%u unit=%u class=%u.",
                        entry->key.c_str(), sighting.quality, sighting.fileIndex,
                        sighting.unitId, sighting.classId);
                    Log([](const D2RL::PluginContext* c, const char* t) { c->LogInfo(t); }, log);
                    std::snprintf(log, sizeof(log),
                        "MapSense drops: announce %s (code=%s unit=%u class=%u chat=%d popup=%d).",
                        label.c_str(), entry->code.c_str(),
                        sighting.unitId, sighting.classId,
                        signals.chatLine ? 1 : 0, signals.popup ? 1 : 0);
                    Log([](const D2RL::PluginContext* c, const char* t) { c->LogInfo(t); }, log);
                }
            }
        }
        for (const auto& announcement : announcements) Announce(announcement);
    } catch (...) {
    }
}

void CALLBACK PumpTimerCallback(PTP_CALLBACK_INSTANCE, void*, PTP_TIMER) noexcept {
    if (Shutdown.load(std::memory_order_acquire)
        || !Active.load(std::memory_order_acquire)
        || Threads == nullptr || Threads->runOnUiThread == nullptr) {
        return;
    }
    if (TickQueued.exchange(true, std::memory_order_acq_rel)) return;
    if (Threads->runOnUiThread(Context, UiTick, nullptr)
        != D2RL::Threads::Result::Success) {
        TickQueued.store(false, std::memory_order_release);
    }
}

// The RVA of the one place in the game's executable sections that holds
// `expected`, or 0 when it is missing or not unique.
template <std::size_t Size>
auto FindUniqueCode(const std::array<std::uint8_t, Size>& expected) noexcept
        -> std::uintptr_t {
    if (Base == nullptr) return 0U;
    const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(Base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0U;
    const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        Base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0U;
    const auto* section = IMAGE_FIRST_SECTION(nt);
    const std::boyer_moore_horspool_searcher searcher(
        expected.begin(), expected.end());
    std::uintptr_t found = 0U;
    for (WORD index = 0; index < nt->FileHeader.NumberOfSections;
         ++index, ++section) {
        if ((section->Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0U) continue;
        const auto* const begin = Base + section->VirtualAddress;
        const auto* const end = begin + section->Misc.VirtualSize;
        for (auto* at = begin;;) {
            at = std::search(at, end, searcher);
            if (at == end) break;
            if (found != 0U) return 0U;
            found = static_cast<std::uintptr_t>(at - Base);
            ++at;
        }
    }
    return found;
}

template <std::size_t Size>
auto CheckBytes(std::uintptr_t rva,
                const std::array<std::uint8_t, Size>& expected) noexcept -> bool {
    return Context->CheckExpectedBytes(
        rva, expected.data(), static_cast<std::uint32_t>(expected.size()));
}

auto ReadWholeFile(const std::filesystem::path& path, std::string& text) -> bool {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return false;
    text.assign(std::istreambuf_iterator<char>(stream),
                std::istreambuf_iterator<char>());
    return true;
}

auto LocalizedName(const std::string& key, const std::string& fallback)
        -> std::string {
    RuffnecKk::Localization::Service service;
    if (Context == nullptr || !service.Bind(Context)) {
        return fallback;
    }
    char text[256]{};
    std::uint32_t needed = 0;
    // The tables' keys are the game's own: service version 2 wants them with the d2r: prefix.
    const auto gameKey = "d2r:" + key;
    if (service.GetStringByKey(Context, key.c_str(), gameKey.c_str(), text,
                               sizeof(text), &needed)
            != D2RL::Localization::Result::Success
        || text[0] == '\0' || key == text || gameKey == text) {
        return fallback;
    }
    auto plain = DropMarkersDetail::PlainItemName(text);
    // A name of icons and a digit alone says nothing: the table's own name does.
    return plain.size() < 2U ? fallback : plain;
}

// Builds the catalogue entries and the light beam flags from the rows and the
// current ticks. A specific unique or set item has its own entry and flag; the
// entry's label is the rarity and base of its row.
void RebuildTicked() {
    auto next = std::make_shared<Entries>();
    auto pillars = std::make_shared<PillarFlags>();
    if (Rows != nullptr) {
        for (const auto& row : *Rows) {
            for (const auto& item : row.items) {
                Entry entry;
                entry.key = item.key;
                entry.code = row.code;
                entry.baseName = row.name;
                entry.itemName = item.name;
                entry.kind = row.kind;
                entry.chatLine = CurrentDrops.enabled
                    && IsDropChatLineEnabled(CurrentDrops, item.key);
                entry.popup = CurrentDrops.enabled
                    && IsDropPopupEnabled(CurrentDrops, item.key);
                entry.pillar = CurrentDrops.enabled
                    && IsDropPillarEnabled(CurrentDrops, item.key);
                switch (row.kind) {
                case DropRowKind::UniqueBase:
                    if (item.fileIndex < PillarFileCapacity) {
                        (*pillars).uniques[item.fileIndex] = entry.pillar ? 1U : 0U;
                    }
                    next->uniques.emplace(item.fileIndex, std::move(entry));
                    break;
                case DropRowKind::SetBase:
                    if (item.fileIndex < PillarFileCapacity) {
                        (*pillars).sets[item.fileIndex] = entry.pillar ? 1U : 0U;
                    }
                    next->sets.emplace(item.fileIndex, std::move(entry));
                    break;
                default:
                    if (row.classId < PillarClassCapacity) {
                        (*pillars).classes[row.classId] = entry.pillar ? 1U : 0U;
                    }
                    next->classes.emplace(row.classId, std::move(entry));
                    break;
                }
            }
        }
    }
    Catalogue = std::move(next);
    PillarTicks = std::move(pillars);
}

} // namespace

auto InitializeDropMarkers(
        const D2RL::PluginContext* context,
        const D2RL::ThreadService* threads) noexcept -> bool {
    Context = context;
    Threads = threads;
    Shutdown.store(false, std::memory_order_release);
    NativeReady = false;
    PillarRoutinesVerified = false;
    if (context == nullptr) return false;
    Base = reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr));

    constexpr std::array<std::uint8_t, 10> localContextExpected{
        0x8B, 0x05, 0x2E, 0x84, 0x99, 0x02, 0xC3, 0xCC, 0xCC, 0xCC};
    constexpr std::array<std::uint8_t, 32> localPlayerExpected{
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x83,
        0xF9, 0x08, 0x0F, 0x83, 0x85, 0x00, 0x00, 0x00, 0x8B, 0xD9, 0x48,
        0x89, 0x5C, 0x24, 0x38, 0x48, 0x83, 0xFB, 0x08, 0x72, 0x19};
    constexpr std::array<std::uint8_t, 32> getXExpected{
        0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x48, 0x85,
        0xC9, 0x75, 0x13, 0x88, 0x4C, 0x24, 0x30, 0x48, 0x8D, 0x4C, 0x24,
        0x30, 0xE8, 0x94, 0xA3, 0xFF, 0xFF, 0x84, 0xC0, 0x74, 0x01};
    constexpr std::array<std::uint8_t, 32> getYExpected{
        0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x48, 0x85,
        0xC9, 0x75, 0x13, 0x88, 0x4C, 0x24, 0x30, 0x48, 0x8D, 0x4C, 0x24,
        0x30, 0xE8, 0x94, 0x9D, 0xFF, 0xFF, 0x84, 0xC0, 0x74, 0x01};
    constexpr std::array<std::uint8_t, 28> hashExpected{
        0x4C, 0x63, 0xCA, 0x48, 0x8D, 0x05, 0x36, 0x93, 0x98, 0x02,
        0x8B, 0xD1, 0x44, 0x8B, 0xC1, 0x49, 0x8B, 0xC9, 0x83, 0xE2,
        0x7F, 0x48, 0xC1, 0xE1, 0x0A, 0x48, 0x03, 0xC8};

    const auto ok = Base != nullptr
        && CheckBytes(GetLocalDataContextRva, localContextExpected)
        && CheckBytes(GetLocalPlayerRva, localPlayerExpected)
        && CheckBytes(GetUnitClientXRva, getXExpected)
        && CheckBytes(GetUnitClientYRva, getYExpected)
        && CheckBytes(ClientUnitHashTableWitnessRva, hashExpected);
    if (!ok) {
        context->LogWarn(
            "MapSense drops: the native fingerprints did not match; rune chat lines are off.");
        return false;
    }
    GetLocalDataContext = reinterpret_cast<GetLocalDataContextFn>(
        Base + GetLocalDataContextRva);
    GetLocalPlayer = reinterpret_cast<GetLocalPlayerFn>(Base + GetLocalPlayerRva);
    GetUnitClientX = reinterpret_cast<GetCoordinateFn>(Base + GetUnitClientXRva);
    GetUnitClientY = reinterpret_cast<GetCoordinateFn>(Base + GetUnitClientYRva);

    // The Pillar column (#1172): its own fingerprint, so a mismatch turns off
    // only the beam. Bytes from the captured D2RLoader 1.4.1 image.
    constexpr std::array<std::uint8_t, 26> attachExpected{
        0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x57, 0x48, 0x81, 0xEC, 0x30,
        0x01, 0x00, 0x00, 0x45, 0x8B, 0xE1, 0x45, 0x8B, 0xF8, 0x8B, 0xFA, 0x48,
        0x8B, 0xF1};
    constexpr std::array<std::uint8_t, 49> removeExpected{
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89,
        0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83,
        0xEC, 0x30, 0x48, 0x8B, 0xF2, 0x4C, 0x8B, 0xF1, 0xE8, 0x2B, 0x49, 0xF4,
        0xFF, 0x33, 0xFF, 0x48, 0x8B, 0xE8, 0x48, 0x8B, 0x98, 0x40, 0x04, 0x00,
        0x00};
    constexpr std::array<std::uint8_t, 13> gfxExpected{
        0x48, 0x85, 0xC9, 0x75, 0x03, 0x33, 0xC0, 0xC3, 0x48, 0x8B, 0x41, 0x78,
        0xC3};
    // mov rax,[rip+0x2BF9F59]; test rax,rax; jz +8; movzx eax,byte [rax+0xB9];
    // ret; jmp fallback.
    constexpr std::array<std::uint8_t, 25> hdExpected{
        0x48, 0x8B, 0x05, 0x59, 0x9F, 0xBF, 0x02, 0x48, 0x85, 0xC0, 0x74, 0x08,
        0x0F, 0xB6, 0x80, 0xB9, 0x00, 0x00, 0x00, 0xC3, 0xE9, 0xE7, 0x9F, 0xE0,
        0xFF};
#if defined(RUFFNECKK_MAPSENSE_PILLAR_FINGERPRINT_SELFTEST) \
    && RUFFNECKK_MAPSENSE_PILLAR_FINGERPRINT_SELFTEST
    // Test build only: one wrong expected byte proves the refusal path.
    auto attachChecked = attachExpected;
    attachChecked[0] ^= 0xFFU;
#else
    const auto& attachChecked = attachExpected;
#endif
    const auto attachOk = CheckBytes(AttachOverlayRva, attachChecked);
    const auto removeOk = CheckBytes(RemoveOverlayNodeRva, removeExpected);
    const auto gfxOk = CheckBytes(GetUnitGfxRva, gfxExpected);
    const auto hdRva = FindUniqueCode(hdExpected);
    const auto hdOk = hdRva != 0U;
    PillarRoutinesVerified = attachOk && removeOk && gfxOk && hdOk;
    LoggedPillarAvailability.reset();
    LoggedGroundWithPillar = 0U;
    LoggedOffGroundWithPillar = 0U;
    if (PillarRoutinesVerified) {
        AttachOverlay = reinterpret_cast<AttachOverlayFn>(Base + AttachOverlayRva);
        RemoveOverlayNode = reinterpret_cast<RemoveOverlayNodeFn>(
            Base + RemoveOverlayNodeRva);
        IsHdGraphics = reinterpret_cast<IsHdGraphicsFn>(Base + hdRva);
        char verified[224]{};
        std::snprintf(verified, sizeof(verified),
            "MapSense drops: Pillar routines verified (add-overlay 0x150280, remove-overlay 0x155CB0, gfx 0x09A600, graphics mode 0x%llX; captured image 0x%llX).",
            static_cast<unsigned long long>(hdRva),
            static_cast<unsigned long long>(IsHdGraphicsCapturedRva));
        context->LogInfo(verified);
    } else {
        AttachOverlay = nullptr;
        RemoveOverlayNode = nullptr;
        IsHdGraphics = nullptr;
        char pillarLine[256]{};
        std::snprintf(pillarLine, sizeof(pillarLine),
            "MapSense drops: Pillar column off (reason=routine-unverified): the add-overlay routine was not found or failed verification (attach=%d remove=%d gfx=%d graphics=%d).",
            attachOk ? 1 : 0, removeOk ? 1 : 0, gfxOk ? 1 : 0, hdOk ? 1 : 0);
        context->LogWarn(pillarLine);
    }

    // The chat path.
    const D2RL::ChatCommandService* chat{};
    PostLocalLine = nullptr;
    ChatPathReason.clear();
    const auto queried = context->QueryService(&chat);
    if (queried != D2RL::ServiceQueryResult::Success) {
        char reason[96]{};
        std::snprintf(reason, sizeof(reason),
            "ChatCommandService query returned %u",
            static_cast<unsigned>(queried));
        ChatPathReason = reason;
    } else if (!D2RL::HasChatCommandServiceField(
                   chat, D2RL::ChatCommandServicePostLocalLineFieldEnd)
        || chat->postLocalLine == nullptr) {
        ChatPathReason = "the loader's ChatCommandService has no postLocalLine";
    } else {
        PostLocalLine = chat->postLocalLine;
    }
    char line[256]{};
    if (PostLocalLine != nullptr) {
        std::snprintf(line, sizeof(line),
            "MapSense drops: native ready; chat path is ChatCommandService.postLocalLine.");
        context->LogInfo(line);
    } else {
        std::snprintf(line, sizeof(line),
            "MapSense drops: native ready; chat path unavailable (%s), lines show as pop-ups.",
            ChatPathReason.c_str());
        context->LogWarn(line);
    }

    PumpTimer = CreateThreadpoolTimer(PumpTimerCallback, nullptr, nullptr);
    if (PumpTimer == nullptr) {
        context->LogWarn("MapSense drops: the pump timer could not be created.");
        return false;
    }
    NativeReady = true;
    return true;
}

void ShutdownDropMarkers() noexcept {
    Shutdown.store(true, std::memory_order_release);
    Active.store(false, std::memory_order_release);
    if (PumpTimer != nullptr) {
        SetThreadpoolTimer(PumpTimer, nullptr, 0U, 0U);
        WaitForThreadpoolTimerCallbacks(PumpTimer, TRUE);
        CloseThreadpoolTimer(PumpTimer);
        PumpTimer = nullptr;
    }
    NativeReady = false;
    PostLocalLine = nullptr;
    // Beams left on ground items go with their units when the game frees
    // them; nothing here owns a node.
    PillarRoutinesVerified = false;
    AttachOverlay = nullptr;
    RemoveOverlayNode = nullptr;
    IsHdGraphics = nullptr;
    Context = nullptr;
    Threads = nullptr;
}

auto DropMarkersPillarAvailability() noexcept -> DropPillarAvailability {
    if (!NativeReady) return DropPillarAvailability::RoutineUnverified;
    return CurrentPillarAvailability();
}

auto LoadDropMarkersRows(
        std::span<const std::filesystem::path> excelDirectories) noexcept
        -> std::size_t {
    try {
        const auto read = [&](const char* name, std::string& text) {
            for (const auto& directory : excelDirectories) {
                if (ReadWholeFile(directory / name, text)) return true;
            }
            return false;
        };
        std::string weapons;
        std::string armor;
        std::string misc;
        std::string itemTypes;
        std::string uniqueItems;
        std::string setItems;
        std::string sets;
        if (!read("weapons.txt", weapons) || !read("armor.txt", armor)
            || !read("misc.txt", misc)) {
            if (Context != nullptr) {
                Context->LogWarn(
                    "MapSense drops: weapons.txt, armor.txt or misc.txt was not found in the active tables; the item list is empty.");
            }
            return 0U;
        }
        // The tables that only add kind words, uniques and sets may be absent.
        (void)read("itemtypes.txt", itemTypes);
        (void)read("uniqueitems.txt", uniqueItems);
        (void)read("setitems.txt", setItems);
        (void)read("sets.txt", sets);
        auto parsed = ParseDropCatalogue(DropTables{
            weapons, armor, misc, itemTypes, uniqueItems, setItems, sets});
        if (!parsed) {
            if (Context != nullptr) {
                Context->LogWarn(
                    "MapSense drops: the item tables lack a name or code column; the item list is empty.");
            }
            return 0U;
        }
        auto list = std::make_shared<std::vector<DropRow>>(std::move(*parsed));
        std::scoped_lock lock(StateMutex);
        std::size_t counts[4]{};
        std::size_t itemCounts[4]{};
        for (auto& row : *list) {
            const auto fallback = row.name.empty() ? row.code : row.name;
            row.name = LocalizedName(row.nameKey, fallback);
            for (auto& item : row.items) {
                item.name = row.kind == DropRowKind::Rune
                        || row.kind == DropRowKind::Misc
                    ? row.name : LocalizedName(item.nameKey, item.name);
                if (!item.detailKey.empty()) {
                    item.detail = LocalizedName(item.detailKey, item.detail);
                }
            }
            ++counts[static_cast<std::size_t>(row.kind)];
            itemCounts[static_cast<std::size_t>(row.kind)] += row.items.size();
        }
        // Runes and misc items keep the table order; the unique and set bases
        // follow, each kind by its base's name.
        std::stable_sort(list->begin(), list->end(),
            [](const DropRow& left, const DropRow& right) {
                if (left.kind != right.kind) return left.kind < right.kind;
                if (left.kind == DropRowKind::Rune
                    || left.kind == DropRowKind::Misc) {
                    return false;
                }
                return left.name < right.name;
            });
        Rows = list;
        RebuildTicked();
        if (Context != nullptr) {
            char text[256]{};
            std::snprintf(text, sizeof(text),
                "MapSense drops: %zu rows read from the active tables (runes=%zu misc=%zu unique_bases=%zu unique_items=%zu set_bases=%zu set_items=%zu).",
                list->size(), counts[0], counts[1], counts[2], itemCounts[2],
                counts[3], itemCounts[3]);
            Context->LogInfo(text);
        }
        return list->size();
    } catch (...) {
        if (Context != nullptr) {
            Context->LogWarn(
                "MapSense drops: reading the item list failed; the item list is empty.");
        }
        return 0U;
    }
}

auto DropMarkersRows() noexcept
        -> std::shared_ptr<const std::vector<DropRow>> {
    std::scoped_lock lock(StateMutex);
    return Rows;
}

void PublishDropMarkersTicks(const DropsOptions& drops) noexcept {
    try {
        std::scoped_lock lock(StateMutex);
        CurrentDrops = drops;
        RebuildTicked();
        if (Context != nullptr
            && (!LoggedEnabled || *LoggedEnabled != drops.enabled)) {
            LoggedEnabled = drops.enabled;
            Context->LogInfo(drops.enabled
                ? "MapSense drops: Drop Markers on."
                : "MapSense drops: Drop Markers off.");
        }
        if (Context != nullptr
            && (!LoggedNameItems || *LoggedNameItems != drops.nameItems)) {
            LoggedNameItems = drops.nameItems;
            Context->LogInfo(drops.nameItems
                ? "MapSense drops: name items before identification on; unique and set items are named by their own name."
                : "MapSense drops: name items before identification off; unique and set items are named by rarity and base.");
        }
    } catch (...) {
    }
}

void BeginDropMarkersGame() noexcept {
    ResetRequested.store(true, std::memory_order_release);
}

void SetDropMarkersActive(bool active) noexcept {
    Active.store(active, std::memory_order_release);
    if (PumpTimer == nullptr || !NativeReady) return;
    if (active) {
        FILETIME due{};
        const auto relative = -static_cast<std::int64_t>(PumpPeriodMilliseconds) * 10'000;
        due.dwLowDateTime = static_cast<DWORD>(relative & 0xFFFFFFFF);
        due.dwHighDateTime = static_cast<DWORD>((relative >> 32) & 0xFFFFFFFF);
        SetThreadpoolTimer(PumpTimer, &due, PumpPeriodMilliseconds, 0U);
    } else {
        SetThreadpoolTimer(PumpTimer, nullptr, 0U, 0U);
    }
}

auto HasDropMarkersPopups() noexcept -> bool {
    std::scoped_lock lock(PopupMutex);
    return !Popups.empty();
}

void DrawDropMarkersPopups(float displayWidth, float displayHeight) noexcept {
    try {
        struct Line final {
            std::string text;
            DropColour colour;
            float alpha;
            bool logDrawn;
        };
        std::vector<Line> lines;
        {
            std::scoped_lock lock(PopupMutex);
            const auto now = std::chrono::steady_clock::now();
            const auto age = [&](const Popup& popup) {
                return std::chrono::duration<float>(now - popup.shown).count();
            };
            while (!Popups.empty()
                   && DropPopupAlpha(age(Popups.front())) <= 0.0F) {
                Popups.pop_front();
            }
            for (auto& popup : Popups) {
                lines.push_back(
                    {popup.text, popup.colour, DropPopupAlpha(age(popup)),
                     !popup.drawnLogged});
                popup.drawnLogged = true;
            }
        }
        if (lines.empty() || displayWidth <= 0.0F || displayHeight <= 0.0F) {
            return;
        }
        auto* font = GetD3D12ImGuiLocalizedFont();
        if (font == nullptr) font = ImGui::GetFont();
        auto* const draw = ImGui::GetForegroundDrawList();
        if (font == nullptr || draw == nullptr) return;
        const auto textHeight = DropPopupTextHeight(displayHeight);
        const auto shadowOffset = (std::max)(1.0F, textHeight * 0.08F);
        for (std::size_t index = 0; index < lines.size(); ++index) {
            const auto& line = lines[index];
            const auto size = font->CalcTextSizeA(
                textHeight, FLT_MAX, 0.0F, line.text.c_str());
            const ImVec2 position{
                std::floor((displayWidth - size.x) * 0.5F),
                std::floor(DropPopupLineTop(displayHeight, index))};
            const auto alpha = static_cast<ImU32>(
                std::clamp(line.alpha, 0.0F, 1.0F) * 255.0F + 0.5F);
            draw->AddText(font, textHeight,
                ImVec2{position.x + shadowOffset, position.y + shadowOffset},
                IM_COL32(0, 0, 0, alpha), line.text.c_str());
            draw->AddText(font, textHeight, position,
                IM_COL32(line.colour.red, line.colour.green, line.colour.blue, alpha),
                line.text.c_str());
            if (line.logDrawn && Context != nullptr) {
                char log[256]{};
                std::snprintf(log, sizeof(log),
                    "MapSense drops: pop-up drawn \"%s\" (display=%.0fx%.0f text=%.1f y=%.0f).",
                    line.text.c_str(), displayWidth, displayHeight, textHeight,
                    position.y);
                Context->LogInfo(log);
            }
        }
    } catch (...) {
    }
}

} // namespace RuffnecKk::MapSense
