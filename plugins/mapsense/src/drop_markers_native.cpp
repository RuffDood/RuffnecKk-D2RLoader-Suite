#include "drop_markers_native.hpp"

#include "d3d12_imgui_host.hpp"
#include "ui_localization.hpp"
#include "unit_reads.hpp"

#include <D2RLPlugin/item.h>
#include <D2RLPlugin/overlay.h>
#include <D2RLPlugin/units.h>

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
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

namespace RuffnecKk::MapSense {
namespace {

// Items, their state and the player come from the loader's services (#1486).
// The light beam still needs the game: the SDK has no call that attaches an
// overlay to a unit. RVAs of the captured D2RLoader 1.4.1 image, each one
// fingerprinted at load; a mismatch turns the beam off.
// Pillar (#1172), proved in #1169 (notes/DROP-MARKERS-PILLAR-OVERLAY.md):
// CLIENT_UnitAttachOverlay(unit, overlayId, type, seedShift, a5, a6, a7),
// CLIENT_UnitRemoveOverlayNode(unit, node), CLIENT_GetUnitGfx(unit).
constexpr std::uintptr_t AttachOverlayRva = 0x150280;
constexpr std::uintptr_t RemoveOverlayNodeRva = 0x155CB0;
constexpr std::uintptr_t GetUnitGfxRva = 0x09A600;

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

constexpr std::uint32_t QualitySet = 5U;
constexpr std::uint32_t QualityUnique = 7U;
// Rows of the unique and set tables the pillar flags cover.
constexpr std::size_t PillarFileCapacity = 8'192U;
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

using AttachOverlayFn = void(__fastcall*)(
    void* unit, std::int32_t overlayId, std::int32_t type, std::int32_t seedShift,
    std::int32_t a5, std::int32_t a6, std::int32_t a7) noexcept;
using RemoveOverlayNodeFn = void(__fastcall*)(void* unit, void* node) noexcept;

struct Sighting final {
    std::uint32_t unitId{};
    std::uint32_t classId{};
    std::uint32_t mode{};
    std::uint32_t x{};
    std::uint32_t y{};
    D2RL::UnitHandle handle{D2RL::InvalidUnitHandle};
    // Read for items on the ground only.
    bool identified{};
    std::uint32_t quality{};
    std::uint32_t fileIndex{};
};

struct ItemPass final {
    std::size_t count{};
    std::array<Sighting, MaximumUnitsPerWalk> sightings{};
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
    bool marker{};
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
const D2RL::UnitService* Units{};
const D2RL::ItemService* Items{};
const D2RL::OverlayService* Overlay{};
std::uint8_t* Base{};
bool NativeReady{};
D2RL::ChatCommands::PostLocalLineFn PostLocalLine{};
AttachOverlayFn AttachOverlay{};
RemoveOverlayNodeFn RemoveOverlayNode{};
bool PillarRoutinesVerified{};
std::shared_ptr<const PillarFlags> PillarTicks;
// The availability the last pass logged, so a change logs once.
std::optional<DropPillarAvailability> LoggedPillarAvailability;
// The last availability read, for the settings panel on the render thread.
std::atomic<DropPillarAvailability> PillarAvailability{
    DropPillarAvailability::RoutineUnverified};
std::uint32_t LoggedGroundWithPillar{};
std::uint32_t LoggedOffGroundWithPillar{};
PTP_TIMER PumpTimer{};
std::atomic_bool Active{};
std::atomic_bool TickQueued{};
std::atomic_bool Shutdown{};

// A ticked item on the ground, in subtiles.
struct GroundMarker final {
    std::uint32_t x{};
    std::uint32_t y{};
    DropRowKind kind{};
};
constexpr std::uint64_t AutomapMarkerLifetimeMilliseconds = 250U;
std::vector<GroundMarker> GroundMarkers; // UI thread
std::atomic_bool GroundMarkersPresent{};
std::mutex AutomapMarkersMutex;
std::vector<DropAutomapMarker> AutomapMarkers; // AutomapMarkersMutex
std::uint64_t AutomapMarkersTick{};            // AutomapMarkersMutex
std::size_t LoggedGroundMarkers{};             // UI thread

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

// The quality and unique or set row of an item unit.
auto ReadItemIdentity(Sighting& sighting) noexcept -> bool {
    D2RL::Items::ItemInfo info{};
    info.structSize = D2RL::Items::ItemInfoSize;
    if (Items->getItemInfoForUnit(Context, sighting.handle, &info)
        != D2RL::Items::Result::Success) {
        return false;
    }
    sighting.quality = static_cast<std::uint32_t>(info.quality);
    sighting.fileIndex = static_cast<std::uint32_t>(info.qualityRecordId);
    sighting.identified = true;
    return true;
}

// Collects every item unit the client knows: on the ground, carried and stored.
auto WalkItems(ItemPass& pass) noexcept -> bool {
    pass.count = 0U;
    D2RL::Units::UnitQuery query{};
    query.structSize = D2RL::Units::UnitQuerySize;
    query.kindMask = D2RL::Units::KindItem;
    query.classId = D2RL::Units::InvalidUnitId;
    const auto collect = [](const D2RL::PluginContext*, const D2RL::Units::UnitInfo* unit,
                             void* data) noexcept -> D2RL::Units::Visit {
        auto& output = *static_cast<ItemPass*>(data);
        if (output.count >= output.sightings.size()) return D2RL::Units::Visit::Stop;
        output.sightings[output.count++] = {
            .unitId = unit->identity.id,
            .classId = unit->identity.classId,
            .mode = unit->mode,
            .x = unit->x,
            .y = unit->y,
        };
        return D2RL::Units::Visit::Continue;
    };
    if (Units->forEachUnit(Context, &query, collect, &pass, nullptr)
        != D2RL::Units::Result::Success) {
        return false;
    }
    for (std::size_t index = 0; index < pass.count; ++index) {
        auto& sighting = pass.sightings[index];
        const auto identity = D2RL::Units::Identity(
            D2RL::Lifecycle::UnitType::Item, sighting.unitId);
        if (Units->handleFromIdentity(Context, &identity, &sighting.handle)
            != D2RL::Units::Result::Success) {
            sighting.handle = D2RL::InvalidUnitHandle;
            continue;
        }
        if (sighting.mode == ItemModeOnGround) (void)ReadItemIdentity(sighting);
    }
    return true;
}

// The local player's position in 16.16 subtiles.
auto ReadLocalPlayerPosition(std::uint32_t& x, std::uint32_t& y) noexcept -> bool {
    D2RL::UnitHandle player{};
    D2RL::Units::UnitInfo info{};
    info.structSize = D2RL::Units::UnitInfoSize;
    if (Units->getLocalPlayer(Context, &player) != D2RL::Units::Result::Success
        || Units->getUnitInfo(Context, player, &info) != D2RL::Units::Result::Success) {
        return false;
    }
    x = info.preciseX;
    y = info.preciseY;
    return true;
}

auto IsNearPlayer(std::uint32_t playerX, std::uint32_t playerY, const Sighting& item) noexcept
        -> bool {
    const auto within = [](std::uint32_t player, std::uint32_t subtile) noexcept {
        const auto difference = static_cast<std::int64_t>(player)
            - (static_cast<std::int64_t>(subtile) << 16U);
        return (difference < 0 ? -difference : difference)
            <= static_cast<std::int64_t>(NearSubtiles) << 16U;
    };
    return within(playerX, item.x) && within(playerY, item.y);
}

// No value while the loader has no view to describe yet; the next pass asks again.
auto CurrentPillarAvailability() noexcept -> std::optional<DropPillarAvailability> {
    if (!PillarRoutinesVerified) return DropPillarAvailability::RoutineUnverified;
    D2RL::Overlay::ViewInfo view{};
    view.structSize = D2RL::Overlay::ViewInfoSize;
    if (Overlay->getViewInfo(Context, &view) != D2RL::Overlay::Result::Success) {
        return std::nullopt;
    }
    return ResolveDropPillarAvailability(
        true, view.mode == D2RL::Overlay::ViewMode::Hd);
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

struct PillarStep final {
    bool onGround{};
    bool ticked{};
    DropPillarAvailability availability{};
    bool mayAct{};
    DropPillarAction action{};
    bool acted{};
    bool done{};
    bool noGfx{};
    bool hasPillar{};
    bool faulted{};
};

// Attaches or removes one item's beam, as PlanDropPillar says. The unit is only
// used inside withNativeUnit: a node freed with its unit is never seen again,
// so nothing is removed twice. No C++ object with a destructor lives in this
// frame.
void __cdecl StepPillar(
        const D2RL::PluginContext*, D2RL::Native::Game*, D2RL::Native::Unit* native,
        void* data) noexcept {
    auto& step = *static_cast<PillarStep*>(data);
    void* const unit = native;
    __try {
        void* node = FindPillarNode(unit);
        step.action = PlanDropPillar(
            step.onGround, step.ticked, step.availability, node != nullptr);
        if (step.action != DropPillarAction::Keep && step.mayAct) {
            step.acted = true;
            if (step.action == DropPillarAction::Attach) {
                // CLIENT_UnitAttachOverlay reads gfx unchecked.
                if (Read<void*>(unit, UnitGfxOffset) == nullptr) {
                    step.noGfx = true;
                } else {
                    AttachOverlay(unit, PillarOverlayId, PillarOverlayType, 0, 0, 0, 0);
                    node = FindPillarNode(unit);
                    step.done = node != nullptr;
                }
            } else {
                RemoveOverlayNode(unit, node);
                node = FindPillarNode(unit);
                step.done = node == nullptr;
            }
        }
        step.hasPillar = node != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        step.faulted = true;
    }
}

auto IsPillarTicked(const PillarFlags* flags, const Sighting& item) noexcept -> bool {
    if (flags == nullptr) return false;
    if (item.quality == QualityUnique) {
        return item.fileIndex < PillarFileCapacity && flags->uniques[item.fileIndex] != 0U;
    }
    if (item.quality == QualitySet) {
        return item.fileIndex < PillarFileCapacity && flags->sets[item.fileIndex] != 0U;
    }
    return item.classId < PillarClassCapacity && flags->classes[item.classId] != 0U;
}

// Every item of the pass, one at a time. False when a step faulted.
auto ApplyPillars(
        const PillarFlags* flags,
        DropPillarAvailability availability,
        ItemPass& items,
        PillarPass& pass) noexcept -> bool {
    for (std::size_t index = 0; index < items.count; ++index) {
        auto& item = items.sightings[index];
        const auto onGround = item.mode == ItemModeOnGround;
        if (item.handle == D2RL::InvalidUnitHandle || (onGround && !item.identified)) continue;
        PillarStep step{
            .onGround = onGround,
            .ticked = onGround && IsPillarTicked(flags, item),
            .availability = availability,
            .mayAct = pass.eventCount < MaximumPillarEventsPerPass,
        };
        const auto result = Units->withNativeUnit(Context, item.handle, StepPillar, &step);
        if (step.faulted || result == D2RL::Units::Result::CallbackFault) return false;
        if (result != D2RL::Units::Result::Success) continue;
        if (step.acted) {
            // The log names a removed item too.
            if (!item.identified) (void)ReadItemIdentity(item);
            pass.events[pass.eventCount++] = {
                .unitId = item.unitId,
                .classId = item.classId,
                .mode = item.mode,
                .quality = item.quality,
                .fileIndex = item.fileIndex,
                .action = step.action,
                .done = step.done,
                .noGfx = step.noGfx,
            };
        }
        if (step.hasPillar) {
            if (onGround) ++pass.groundWithPillar;
            else ++pass.offGroundWithPillar;
        }
    }
    return true;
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

// Reads the graphics mode on the UI thread and logs a change once.
void RefreshPillarAvailability() {
    const auto current = CurrentPillarAvailability();
    if (!current) return;
    const auto availability = *current;
    PillarAvailability.store(availability, std::memory_order_release);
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
}

// One Pillar pass on the UI thread: applies the beams, logs each attach or
// remove and each change in the beam counts.
void RunPillarPass(ItemPass& items) {
    if (!PillarRoutinesVerified || !LoggedPillarAvailability) return;
    const auto availability = *LoggedPillarAvailability;
    std::shared_ptr<const PillarFlags> flags;
    {
        std::scoped_lock lock(StateMutex);
        flags = PillarTicks;
    }
    PillarPass pass{};
    if (!ApplyPillars(flags.get(), availability, items, pass)) {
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
        RefreshPillarAvailability();
        // One tick at a time, on the UI thread.
        static ItemPass items;
        if (!WalkItems(items)) return;
        RunPillarPass(items);
        std::uint32_t playerX = 0;
        std::uint32_t playerY = 0;
        const auto havePlayer = ReadLocalPlayerPosition(playerX, playerY);

        std::vector<GroundMarker> groundMarkers;
        std::vector<Announcement> announcements;
        const auto pattern = UiText(UiTextId::DropDroppedLine);
        const auto chatPathAvailable = PostLocalLine != nullptr;
        {
            std::scoped_lock lock(StateMutex);
            const auto nameItems = CurrentDrops.nameItems;
            for (std::size_t index = 0; index < items.count; ++index) {
                const auto& sighting = items.sightings[index];
                if (sighting.mode == ItemModeStored
                    || sighting.mode == ItemModeEquipped
                    || sighting.mode == ItemModeInBelt
                    || sighting.mode == ItemModeCursor
                    || sighting.mode == ItemModeSocketed) {
                    Policy.ObserveCarried(sighting.unitId);
                    continue;
                }
                if (sighting.mode == ItemModeOnGround && sighting.identified
                    && entries != nullptr) {
                    const auto* const marked = ResolveEntry(
                        *entries, sighting.classId, sighting.quality,
                        sighting.fileIndex);
                    if (marked != nullptr && marked->marker) {
                        groundMarkers.push_back({sighting.x, sighting.y, marked->kind});
                    }
                }
                if (sighting.mode != ItemModeOnGround || !sighting.identified
                    || !havePlayer) {
                    continue;
                }
                if (entries == nullptr) continue;
                const auto* const entry = ResolveEntry(
                    *entries, sighting.classId, sighting.quality,
                    sighting.fileIndex);
                // Items outside the catalogue (plain weapons, armor, an
                // unlisted unique) are not tracked.
                if (entry == nullptr) continue;
                const auto isNear = IsNearPlayer(playerX, playerY, sighting);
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
        GroundMarkers.swap(groundMarkers);
        GroundMarkersPresent.store(!GroundMarkers.empty(), std::memory_order_release);
        if (GroundMarkers.size() != LoggedGroundMarkers) {
            char log[96]{};
            std::snprintf(log, sizeof(log), "MapSense drops: map markers on the ground=%zu (was %zu).",
                GroundMarkers.size(), LoggedGroundMarkers);
            Log([](const D2RL::PluginContext* c, const char* t) { c->LogInfo(t); }, log);
            LoggedGroundMarkers = GroundMarkers.size();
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

template <std::size_t Size>
auto CheckBytes(std::uintptr_t rva,
                const std::array<std::uint8_t, Size>& expected) noexcept -> bool {
    return Context->CheckExpectedBytes(
        rva, expected.data(), static_cast<std::uint32_t>(expected.size()));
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
                entry.marker = CurrentDrops.enabled
                    && IsDropMarkerEnabled(CurrentDrops, item.key);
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

    // The game's items come from the loader: no game address is needed for them.
    Units = nullptr;
    Items = nullptr;
    Overlay = nullptr;
    const auto unitsQueried = context->QueryService(&Units);
    const auto itemsQueried = context->QueryService(&Items);
    const auto overlayQueried = context->QueryService(&Overlay);
    if (Base == nullptr
        || unitsQueried != D2RL::ServiceQueryResult::Success
        || itemsQueried != D2RL::ServiceQueryResult::Success
        || overlayQueried != D2RL::ServiceQueryResult::Success
        || !D2RL::HasUnitServiceField(Units, D2RL::UnitServiceWithNativeUnitFieldEnd)
        || !D2RL::HasItemServiceField(Items, D2RL::ItemServiceUnitReadsFieldEnd)
        || !D2RL::HasOverlayServiceField(Overlay, D2RL::OverlayServiceWorldToAutomapFieldEnd)
        || Units->handleFromIdentity == nullptr || Units->getUnitInfo == nullptr
        || Units->getLocalPlayer == nullptr || Units->forEachUnit == nullptr
        || Units->withNativeUnit == nullptr || Items->getItemInfoForUnit == nullptr
        || Overlay->getViewInfo == nullptr) {
        char refused[192]{};
        std::snprintf(refused, sizeof(refused),
            "MapSense drops: the loader's item services are not available (units=%u items=%u overlay=%u); Drop Markers is off.",
            static_cast<unsigned>(unitsQueried), static_cast<unsigned>(itemsQueried),
            static_cast<unsigned>(overlayQueried));
        context->LogWarn(refused);
        return false;
    }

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
    PillarRoutinesVerified = attachOk && removeOk && gfxOk;
    LoggedPillarAvailability.reset();
    PillarAvailability.store(
        PillarRoutinesVerified ? DropPillarAvailability::Available
                               : DropPillarAvailability::RoutineUnverified,
        std::memory_order_release);
    LoggedGroundWithPillar = 0U;
    LoggedOffGroundWithPillar = 0U;
    if (PillarRoutinesVerified) {
        AttachOverlay = reinterpret_cast<AttachOverlayFn>(Base + AttachOverlayRva);
        RemoveOverlayNode = reinterpret_cast<RemoveOverlayNodeFn>(
            Base + RemoveOverlayNodeRva);
        char verified[224]{};
        std::snprintf(verified, sizeof(verified),
            "MapSense drops: Pillar routines verified (add-overlay 0x150280, remove-overlay 0x155CB0, gfx 0x09A600).");
        context->LogInfo(verified);
    } else {
        AttachOverlay = nullptr;
        RemoveOverlayNode = nullptr;
        char pillarLine[256]{};
        std::snprintf(pillarLine, sizeof(pillarLine),
            "MapSense drops: Pillar column off (reason=routine-unverified): the add-overlay routine was not found or failed verification (attach=%d remove=%d gfx=%d).",
            attachOk ? 1 : 0, removeOk ? 1 : 0, gfxOk ? 1 : 0);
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
    Context = nullptr;
    Threads = nullptr;
}

auto DropMarkersPillarAvailability() noexcept -> DropPillarAvailability {
    if (!NativeReady) return DropPillarAvailability::RoutineUnverified;
    return PillarAvailability.load(std::memory_order_acquire);
}

auto LoadDropMarkersRows(
        std::span<const std::filesystem::path> modDirectories,
        std::span<const std::filesystem::path> vanillaDirectories) noexcept
        -> std::size_t {
    try {
        std::size_t vanillaTables = 0;
        const auto read = [&](const char* name, std::string& text) {
            const auto source = ReadDropTable(
                modDirectories, vanillaDirectories, name, text);
            if (source == DropTableSource::Vanilla) ++vanillaTables;
            if (source == DropTableSource::ModBinaryOnly && Context != nullptr) {
                char warning[192]{};
                std::snprintf(warning, sizeof(warning),
                    "MapSense drops: the mod ships %s.bin without %s.txt, so this table is not read; the vanilla one could name the wrong items.",
                    name, name);
                Context->LogWarn(warning);
            }
            return source == DropTableSource::Mod
                || source == DropTableSource::Vanilla;
        };
        // The runes come from the game's loaded tables; the TXT files give the rest.
        std::vector<UnitReads::RuneRow> loadedRunes;
        const auto runesLoaded = UnitReads::Runes(loadedRunes);
        if (Context != nullptr) {
            if (runesLoaded) {
                char text[96]{};
                std::snprintf(text, sizeof(text),
                    "MapSense drops: %zu runes read from the loaded tables.", loadedRunes.size());
                Context->LogInfo(text);
            } else {
                Context->LogWarn(
                    "MapSense drops: DataTableService could not read the runes; they come from misc.txt.");
            }
        }
        std::string weapons;
        std::string armor;
        std::string misc;
        std::string itemTypes;
        std::string uniqueItems;
        std::string setItems;
        std::string sets;
        const auto itemTexts = read("weapons", weapons) && read("armor", armor)
            && read("misc", misc);
        if (!itemTexts && Context != nullptr) {
            Context->LogWarn(runesLoaded
                ? "MapSense drops: no usable weapons.txt, armor.txt or misc.txt; only runes are listed."
                : "MapSense drops: no usable weapons.txt, armor.txt or misc.txt; the item list is empty.");
        }
        if (!itemTexts && !runesLoaded) return 0U;
        // The tables that only add kind words, uniques and sets may be absent.
        (void)read("itemtypes", itemTypes);
        (void)read("uniqueitems", uniqueItems);
        (void)read("setitems", setItems);
        (void)read("sets", sets);
        std::optional<std::vector<DropRow>> parsed;
        if (itemTexts) {
            parsed = ParseDropCatalogue(DropTables{
                weapons, armor, misc, itemTypes, uniqueItems, setItems, sets});
            if (!parsed && Context != nullptr) {
                Context->LogWarn(runesLoaded
                    ? "MapSense drops: the item tables lack a name or code column; only runes are listed."
                    : "MapSense drops: the item tables lack a name or code column; the item list is empty.");
            }
            if (!parsed && !runesLoaded) return 0U;
        }
        if (!parsed) parsed.emplace();
        if (runesLoaded) {
            std::vector<DropRow> runeRows;
            for (auto& rune : loadedRunes) {
                runeRows.push_back(MakeRuneRow(
                    std::move(rune.code), std::move(rune.name), rune.classId));
            }
            ReplaceRunes(*parsed, std::move(runeRows));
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
            if (vanillaTables != 0U) {
                std::snprintf(text, sizeof(text),
                    "MapSense drops: %zu of 7 item tables are vanilla; the active mod, if any, does not replace them.",
                    vanillaTables);
                Context->LogInfo(text);
            }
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

void ProjectDropMarkers(const AutomapFrame& frame) noexcept {
    try {
        static std::vector<DropAutomapMarker> projected; // UI thread
        projected.clear();
        if (Active.load(std::memory_order_acquire)) {
            for (const auto& marker : GroundMarkers) {
                // The middle of the item's subtile, in client coordinates.
                const auto subtileX = static_cast<std::int32_t>(marker.x);
                const auto subtileY = static_cast<std::int32_t>(marker.y);
                std::int32_t x{};
                std::int32_t y{};
                if (!ProjectClientToAutomap(frame, 16 * (subtileX - subtileY),
                        8 * (subtileX + subtileY + 1), x, y)
                    || x < frame.clipLeft || y < frame.clipTop
                    || x >= frame.clipLeft + frame.clipWidth
                    || y >= frame.clipTop + frame.clipHeight) {
                    continue;
                }
                projected.push_back(
                    {x, y, frame.nativeWidth, frame.nativeHeight, marker.kind});
            }
        }
        const std::scoped_lock lock(AutomapMarkersMutex);
        AutomapMarkers.swap(projected);
        AutomapMarkersTick = GetTickCount64();
    } catch (...) {
    }
}

auto HasDropMarkersOnGround() noexcept -> bool {
    return Active.load(std::memory_order_acquire)
        && GroundMarkersPresent.load(std::memory_order_acquire);
}

void AcquireDropAutomapMarkers(std::vector<DropAutomapMarker>& markers) noexcept {
    markers.clear();
    if (!HasDropMarkersOnGround()) return;
    try {
        const std::scoped_lock lock(AutomapMarkersMutex);
        if (GetTickCount64() - AutomapMarkersTick > AutomapMarkerLifetimeMilliseconds) return;
        markers = AutomapMarkers;
    } catch (...) {
        markers.clear();
    }
}

auto WantsDropAutomapMarkersFrame() noexcept -> bool {
    if (!HasDropMarkersOnGround()) return false;
    const std::scoped_lock lock(AutomapMarkersMutex);
    return !AutomapMarkers.empty()
        && GetTickCount64() - AutomapMarkersTick <= AutomapMarkerLifetimeMilliseconds;
}

void SetDropMarkersActive(bool active) noexcept {
    Active.store(active, std::memory_order_release);
    // The next scan of a new game sets it again.
    if (!active) GroundMarkersPresent.store(false, std::memory_order_release);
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

void DrawDropMarkersPopups(
        float displayWidth,
        float displayHeight,
        ImFont* (*selectFont)(const char* text) noexcept) noexcept {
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
        auto* const draw = ImGui::GetForegroundDrawList();
        if (selectFont == nullptr || draw == nullptr) return;
        const auto textHeight = DropPopupTextHeight(displayHeight);
        const auto shadowOffset = (std::max)(1.0F, textHeight * 0.08F);
        for (std::size_t index = 0; index < lines.size(); ++index) {
            const auto& line = lines[index];
            auto* const font = selectFont(line.text.c_str());
            if (font == nullptr) continue;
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
