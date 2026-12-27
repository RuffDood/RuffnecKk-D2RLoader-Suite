#pragma once

#include "game_sites.hpp"
#include "map_occluders.hpp"
#include "unit_reads.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace RuffnecKk::MapSense::GroundItemTooltip {
namespace {

const std::uintptr_t& HitTest = GameSites::Rva(GameSites::Table::TooltipHitTest);
const std::uintptr_t& SelectedUnit = GameSites::Rva(GameSites::Table::TooltipSelectedUnit);
// The client's slot, 0 to 7, that SelectedUnit takes. It is not the data context of a map or a
// unit, which selects the data bank (1 to 3); no service gives it.
const std::uintptr_t& LocalClient = GameSites::Rva(GameSites::Table::GetLocalDataContext);
constexpr ULONGLONG MaximumAge = 100U;
// The frame around a box, in pixels of a 720-pixel-high screen.
constexpr int LabelBorder = 2;
constexpr int TooltipBorder = 8;

using HitTestFn = bool(__fastcall*)(void*, const void*, bool) noexcept;
using ClientFn = unsigned(__fastcall*)() noexcept;
using SelectedUnitFn = const void*(__fastcall*)(unsigned) noexcept;

HitTestFn Original{};
std::uintptr_t Base{};
std::atomic_bool Ready{};
std::atomic_bool Enabled{};
std::mutex SnapshotMutex;
bool GameplayActive{};
bool Preference{};
std::uint64_t Epoch{};
std::atomic_bool ValidationQueued{};
struct Snapshot {
    std::string text;
    POINT cursor{};
    std::uint32_t id{};
    ULONGLONG seen{};
    ULONGLONG built{};
};
Snapshot Current;

template <typename F>
F At(std::uint64_t rva) noexcept {
    return reinterpret_cast<F>(Base + rva);
}

std::uint32_t ReadField(const void* value, std::size_t offset) noexcept {
    std::uint32_t result{};
    std::memcpy(&result, static_cast<const char*>(value) + offset, sizeof(result));
    return result;
}

bool SamePoint(POINT a, POINT b) noexcept {
    return a.x == b.x && a.y == b.y;
}

// The hit test runs once per ground label per frame. Under Wine a cursor query is a
// display-server round trip while the pointer is still, so one answer serves every label
// tested within the same millisecond. Call with SnapshotMutex held.
struct CursorSample {
    POINT point{};
    LONGLONG taken{};
    bool valid{};
};
CursorSample HitTestCursor;

bool HitTestCursorLocked(POINT& out) noexcept {
    static const LONGLONG lifetime = [] {
        LARGE_INTEGER frequency{};
        return QueryPerformanceFrequency(&frequency) ? frequency.QuadPart / 1000 : 0;
    }();
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (!HitTestCursor.valid || now.QuadPart - HitTestCursor.taken >= lifetime
        || now.QuadPart < HitTestCursor.taken) {
        HitTestCursor.valid = GetCursorPos(&HitTestCursor.point) != FALSE;
        HitTestCursor.taken = now.QuadPart;
    }
    out = HitTestCursor.point;
    return HitTestCursor.valid;
}

std::string CopyTooltip(const std::string& text) {
    if (text.empty() || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                            static_cast<int>(text.size()), nullptr, 0)) return {};
    std::string plain;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto* c = text.data() + i;
        if (i + 3 < text.size() && std::memcmp(c, "\xEE\x81\xBE", 3) == 0) {
            i += 3;
            continue;
        }
        if (static_cast<unsigned char>(*c) >= 32 || *c == '\n') plain.push_back(*c);
    }
    // The game's tooltip stores the last displayed line first.
    std::string display;
    for (auto end = plain.size(); end > 0;) {
        const auto separator = plain.rfind('\n', end - 1);
        const auto start = separator == std::string::npos ? 0 : separator + 1;
        if (start < end) {
            if (!display.empty()) display.push_back('\n');
            display.append(plain, start, end - start);
        }
        end = start == 0 ? 0 : start - 1;
    }
    return display;
}

// The item of a label, and the unit the game has selected.
struct LabelUnits {
    UnitReads::ItemState item;
    D2RL::UnitHandle selected{};

    bool Shown() const noexcept {
        return item.handle != D2RL::InvalidUnitHandle && item.onGround && item.identified
            && selected == item.handle;
    }
};

// No value means a service could not answer: the current tooltip then stays until its age ends it.
std::optional<LabelUnits> ReadLabelUnits(std::uint32_t id) noexcept {
    const auto client = At<ClientFn>(LocalClient)();
    if (client >= 8U) return LabelUnits{};
    const auto item = UnitReads::ItemById(id);
    const auto selected = UnitReads::HandleFromNative(At<SelectedUnitFn>(SelectedUnit)(client));
    if (!item || !selected) return std::nullopt;
    return LabelUnits{*item, *selected};
}

// The game's own item tooltip. Its general tooltip function (text, screen rectangle, style, footer)
// hands the text to the game's TooltipsPanel, which lays it out, draws it and forgets it each frame.
// UI thread only, as the game's widgets do it. PluginSDK 0.6.0 has no call for it
// (D2RLoader/PluginSDK#81). When the witnesses fail, or in legacy graphics, the plain box stays.
using ShowTooltipFn = void(__fastcall*)(const char*, const int*, const void*, const char*) noexcept;
using HdGraphicsFn = bool(__fastcall*)() noexcept;
constexpr std::size_t TooltipStyleBytes = 600U;
constexpr std::size_t MaximumNativeText = 0x3FFEU;
ShowTooltipFn ShowTooltip{};
HdGraphicsFn HdGraphics{};
const unsigned char* TooltipStyle{};

struct NativeText {
    std::string text;
    std::uint64_t epoch{};
    std::uint32_t id{};
    ULONGLONG built{};
};
NativeText NativeCache; // UI thread only.

bool Readable(std::uintptr_t address, std::size_t size) noexcept {
    MEMORY_BASIC_INFORMATION page{};
    if (VirtualQuery(reinterpret_cast<const void*>(address), &page, sizeof(page)) != sizeof(page)
        || page.State != MEM_COMMIT || (page.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) return false;
    return address + size
        <= reinterpret_cast<std::uintptr_t>(page.BaseAddress) + page.RegionSize;
}

std::uintptr_t LeaTarget(std::uintptr_t instruction) noexcept {
    std::int32_t distance{};
    std::memcpy(&distance, reinterpret_cast<const void*>(instruction + 3U), sizeof(distance));
    return instruction + 7U + static_cast<std::intptr_t>(distance);
}

// Null when bound; otherwise what did not match.
const char* BindNativeTooltip() noexcept {
    constexpr std::uintptr_t show = 0x843CA0, panel = 0x843D04, style = 0x2CE758, hd = 0x846210;
    constexpr unsigned char showBytes[] = {
        0x48,0x89,0x6c,0x24,0x20,0x57,0x41,0x56,0x41,0x57,0x48,0x83,0xec,0x40,0x49,0x8b,
        0xe9,0x4d,0x8b,0xf0,0x4c,0x8b,0xfa,0x48,0x8b,0xf9,0x48,0x85,0xc9,0x75,0x13};
    constexpr unsigned char panelLea[] = {0x48,0x8d,0x15};
    constexpr unsigned char styleLea[] = {0x48,0x8d,0x05};
    // The bytes before the load: another plugin may rewrite the copy loop after it (seen on pd2rX).
    constexpr unsigned char styleBefore[] = {0x48,0x8d,0x4d,0xc0};
    constexpr char panelName[] = "TooltipsPanel";
    const auto same = [](std::uintptr_t at, const void* bytes, std::size_t size) noexcept {
        return Readable(at, size)
            && std::memcmp(reinterpret_cast<const void*>(at), bytes, size) == 0;
    };
    if (!same(Base + show, showBytes, sizeof(showBytes))) return "the tooltip function";
    if (!same(Base + panel, panelLea, sizeof(panelLea)) || !Readable(Base + panel, 7U)
        || !same(LeaTarget(Base + panel), panelName, sizeof(panelName))) return "the tooltip panel";
    if (!same(Base + style, styleLea, sizeof(styleLea))
        || !same(Base + style - sizeof(styleBefore), styleBefore, sizeof(styleBefore))
        || !Readable(LeaTarget(Base + style), TooltipStyleBytes)) return "the item tooltip style";
    constexpr unsigned char hdLoad[] = {0x48,0x8b,0x05};
    constexpr unsigned char hdTest[] = {0x48,0x85,0xc0,0x74,0x08,0x0f,0xb6,0x80};
    if (!same(Base + hd, hdLoad, sizeof(hdLoad)) || !same(Base + hd + 7U, hdTest, sizeof(hdTest)))
        return "the graphics mode";
    TooltipStyle = reinterpret_cast<const unsigned char*>(LeaTarget(Base + style));
    HdGraphics = At<HdGraphicsFn>(hd);
    ShowTooltip = At<ShowTooltipFn>(show);
    return nullptr;
}

// Shows the hovered label's item for this frame. False: the caller keeps the plain box.
bool ShowNative(const LabelUnits& units, std::uint32_t id, const int (&bounds)[4],
                std::uint64_t epoch) noexcept {
    const auto now = GetTickCount64();
    if (NativeCache.id != id || NativeCache.epoch != epoch || NativeCache.text.empty()
        || now - NativeCache.built >= 250U) {
        std::string text;
        if (!UnitReads::ItemTooltip(units.item.handle, text)
            || text.size() > MaximumNativeText) return false;
        NativeCache = {std::move(text), epoch, id, now};
    }
    alignas(16) unsigned char style[TooltipStyleBytes];
    std::memcpy(style, TooltipStyle, sizeof(style));
    alignas(16) const int rectangle[4]{bounds[0], bounds[1], bounds[2], bounds[3]};
    ShowTooltip(NativeCache.text.c_str(), rectangle, style, "");
    return true;
}

// Every tooltip of the game goes through its tooltip function into the panel's list: a data
// pointer and a count at PanelRecords, records of RecordBytes with two boxes (the text and its
// second column) as x, y, width, height. The map symbols are cut out of them.
using FindPanelFn = unsigned char*(__fastcall*)(void*, const char*) noexcept;
constexpr std::size_t PanelRecords = 0x168U;
constexpr std::size_t RecordBytes = 0x2E8U;
constexpr std::size_t RecordBoxes = 0x60U;
ShowTooltipFn OriginalShowTooltip{};
FindPanelFn FindPanel{};
void* const* PanelRoot{};

void PublishBox(std::uint64_t key, const int (&box)[4], int border) noexcept {
    if (box[2] <= 0 || box[3] <= 0 || box[2] > 32768 || box[3] > 32768) return;
    border = border * (std::max)(720, MapOccluders::ScreenHeight.load(std::memory_order_relaxed)) / 720;
    MapOccluders::Shared.Publish(key,
        {static_cast<float>(box[0] - border), static_cast<float>(box[1] - border),
         static_cast<float>(box[0] + box[2] + border), static_cast<float>(box[1] + box[3] + border)},
        GetTickCount64());
}

// The mouse is on a ground item itself, not on a label: the game shows the item's name through its
// tooltip function, at a point (no width, no height). With Ctrl held the full tooltip goes against
// that name's frame.
void ShowForHoveredItem(const int* rectangle, const int (&name)[4]) noexcept {
    if (!Enabled.load(std::memory_order_acquire) || rectangle == nullptr
        || rectangle[2] != 0 || rectangle[3] != 0 || name[2] <= 0 || name[3] <= 0
        || !IsD3D12ImGuiControlHeld() || IsPointerOverD3D12ImGuiMenu() || !HdGraphics()) return;
    const auto client = At<ClientFn>(LocalClient)();
    if (client >= 8U) return;
    const auto* const unit = At<SelectedUnitFn>(SelectedUnit)(client);
    if (unit == nullptr || ReadField(unit, 0U) != 4U) return; // 4: an item
    const auto id = ReadField(unit, 8U);
    const auto units = ReadLabelUnits(id);
    if (!units || !units->Shown()) return;
    const int border = TooltipBorder
        * (std::max)(720, MapOccluders::ScreenHeight.load(std::memory_order_relaxed)) / 720;
    const int bounds[4]{name[0] - border, name[1] - border,
                        name[2] + 2 * border, name[3] + 2 * border};
    std::uint64_t epoch{};
    {
        const std::lock_guard lock(SnapshotMutex);
        epoch = Epoch;
    }
    ShowNative(*units, id, bounds, epoch);
}

void __fastcall ObserveTooltip(const char* text, const int* rectangle, const void* style,
                               const char* footer) noexcept {
    OriginalShowTooltip(text, rectangle, style, footer);
    if (text == nullptr || *text == '\0' || *PanelRoot == nullptr) return;
    const auto* const panel = FindPanel(*PanelRoot, "TooltipsPanel");
    if (panel == nullptr) return;
    const unsigned char* records{};
    std::uint64_t count{};
    std::memcpy(&records, panel + PanelRecords, sizeof(records));
    std::memcpy(&count, panel + PanelRecords + 8U, sizeof(count));
    if (records == nullptr || count == 0U || count > 64U) return;
    int boxes[2][4]{};
    std::memcpy(boxes, records + (count - 1U) * RecordBytes + RecordBoxes, sizeof(boxes));
    const auto key = MapOccluders::TooltipKey + (count - 1U) * 2U;
    PublishBox(key, boxes[0], TooltipBorder);
    PublishBox(key + 1U, boxes[1], TooltipBorder);
    static bool showing{}; // UI thread only: ShowNative comes back here.
    if (showing) return;
    showing = true;
    ShowForHoveredItem(rectangle, boxes[0]);
    showing = false;
}

bool ObserveTooltips(const D2RL::PluginContext* context) noexcept {
    constexpr std::uintptr_t show = 0x843CA0, root = 0x843CEE, find = 0x843D0B;
    constexpr std::uintptr_t queue = 0x880160, clamp = 0x8DA750;
    constexpr unsigned char entry[] = {
        0x48,0x89,0x6c,0x24,0x20,0x57,0x41,0x56,0x41,0x57,0x48,0x83,0xec,0x40};
    constexpr unsigned char rootLoad[] = {0x48,0x8b,0x0d};
    constexpr unsigned char list[] = {0x4c,0x8d,0xb1,0x68,0x01,0x00,0x00};
    constexpr unsigned char stride[] = {0x48,0x69,0xc8,0xe8,0x02,0x00,0x00};
    constexpr unsigned char boxes[] = {
        0x44,0x8b,0x41,0x78,0x4c,0x8b,0xc9,0x8b,0x0a,0x44,0x8b,0x52,0x08,0x45,0x8b,0x59,0x60};
    const auto same = [](std::uintptr_t at, const void* bytes, std::size_t size) noexcept {
        return Readable(at, size)
            && std::memcmp(reinterpret_cast<const void*>(at), bytes, size) == 0;
    };
    if (ShowTooltip == nullptr || !same(Base + root, rootLoad, sizeof(rootLoad))
        || !Readable(Base + find, 5U)
        || *reinterpret_cast<const unsigned char*>(Base + find) != 0xE8U
        || !same(Base + queue + 0x1AU, list, sizeof(list))
        || !same(Base + queue + 0x61U, stride, sizeof(stride))
        || !same(Base + clamp, boxes, sizeof(boxes))) return false;
    std::int32_t distance{};
    std::memcpy(&distance, reinterpret_cast<const void*>(Base + find + 1U), sizeof(distance));
    FindPanel = reinterpret_cast<FindPanelFn>(
        Base + find + 5U + static_cast<std::intptr_t>(distance));
    PanelRoot = reinterpret_cast<void* const*>(LeaTarget(Base + root));
    return context->InstallInlineHook(show, entry, static_cast<std::uint32_t>(sizeof(entry)),
        ObserveTooltip, &OriginalShowTooltip);
}

bool __fastcall ObserveHit(void* labels, const void* record, bool selected) noexcept {
    // The game tests every label it shows, each frame.
    if (HdGraphics != nullptr && HdGraphics()) {
        int box[4]{};
        std::memcpy(box, record, sizeof(box));
        PublishBox(ReadField(record, 0x10), box, LabelBorder);
    }
    // A label behind the open MapSense menu must not show its tooltip.
    if (!Enabled.load(std::memory_order_acquire) || selected
        || IsPointerOverD3D12ImGuiMenu())
        return Original(labels, record, selected);
    if (ShowTooltip != nullptr && HdGraphics()) {
        // In HD graphics a label's record starts with its rectangle in screen pixels.
        int bounds[4]{};
        std::memcpy(bounds, record, sizeof(bounds));
        const auto item = ReadField(record, 0x10);
        const auto hit = Original(labels, record, selected);
        if (!hit || !Enabled.load(std::memory_order_acquire)
            || !IsD3D12ImGuiControlHeld()) return hit;
        const auto units = ReadLabelUnits(item);
        if (!units || !units->Shown()) return hit;
        std::uint64_t epoch{};
        {
            const std::lock_guard lock(SnapshotMutex);
            epoch = Epoch;
            Current = {};
        }
        ShowNative(*units, item, bounds, epoch);
        return hit;
    }
    POINT before{};
    bool haveBefore{};
    std::uint64_t epoch{};
    {
        const std::lock_guard lock(SnapshotMutex);
        haveBefore = HitTestCursorLocked(before);
        epoch = Epoch;
    }
    const auto handled = Original(labels, record, selected);
    if (!haveBefore || !Enabled.load(std::memory_order_acquire)) return handled;

    POINT cursor{};
    {
        const std::lock_guard lock(SnapshotMutex);
        if (!HitTestCursorLocked(cursor)) return handled;
    }
    if (!SamePoint(before, cursor)) return handled;
    if (!IsD3D12ImGuiControlHeld()) {
        const std::lock_guard lock(SnapshotMutex);
        Current = {};
        return handled;
    }
    const auto id = ReadField(record, 0x10);
    // A handled miss can clear native selection and still return true.
    const auto units = handled ? ReadLabelUnits(id) : std::optional<LabelUnits>{LabelUnits{}};
    if (!units) return handled;

    const auto now = GetTickCount64();
    {
        const std::lock_guard lock(SnapshotMutex);
        if (!Enabled.load(std::memory_order_relaxed) || epoch != Epoch) return handled;
        if (!units->Shown()) {
            if (Current.id == id || !SamePoint(Current.cursor, cursor)
                || (units->selected != D2RL::InvalidUnitHandle
                    && units->selected == units->item.handle))
                Current = {};
            return handled;
        }
        if (Current.id == id && !Current.text.empty() && now - Current.built < 250U) {
            Current.cursor = cursor;
            Current.seen = now;
            return handled;
        }
        Current = {};
    }

    std::string native;
    std::string text;
    if (UnitReads::ItemTooltip(units->item.handle, native)) {
        try { text = CopyTooltip(native); } catch (...) {}
    }
    if (!text.empty()) {
        const std::lock_guard lock(SnapshotMutex);
        if (Enabled.load(std::memory_order_relaxed) && epoch == Epoch)
            Current = {std::move(text), cursor, id, now, now};
    }
    return handled;
}

void __cdecl ValidateOnUi(const D2RL::PluginContext*, void*) noexcept {
    const std::lock_guard lock(SnapshotMutex);
    ValidationQueued.store(false, std::memory_order_release);
    if (!Enabled.load(std::memory_order_relaxed) || Current.text.empty()) return;
    const auto units = ReadLabelUnits(Current.id);
    if (units && !units->Shown()) Current = {};
}

void RequestValidation(const D2RL::PluginContext* context,
                       const D2RL::ThreadService* threadService) noexcept {
    if (!context || !threadService || !threadService->runOnUiThread
        || ValidationQueued.exchange(true, std::memory_order_acq_rel)) return;
    if (threadService->runOnUiThread(context, ValidateOnUi, nullptr)
        != D2RL::Threads::Result::Success)
        ValidationQueued.store(false, std::memory_order_release);
}

bool Initialize(const D2RL::PluginContext* context) noexcept {
    // Ground-label hit-test entry and its selected-item branch, the selected unit and the client
    // slot it takes: all found by their bytes at load (game_patterns.h, feature "item_tooltip").
    // The item and its text come from UnitService and ItemService.
    if (!GameSites::Ready(GameSites::Table::Feature_item_tooltip)
        || !UnitReads::BindItems(context)) return false;

    Base = static_cast<std::uintptr_t>(context->exeBase);
    if (const auto* const missing = BindNativeTooltip()) {
        char message[160]{};
        std::snprintf(message, sizeof(message),
            "MapSense: ground item tooltips use the plain box; %s was not recognized.", missing);
        context->LogWarn(message);
    } else {
        context->LogInfo("MapSense: ground item tooltips use the game's own item tooltip.");
    }
    if (!ObserveTooltips(context))
        context->LogWarn("MapSense: map symbols can show over game tooltips; the tooltip list was not recognized.");
    constexpr unsigned char entry[] = {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x41,0x54,0x41,0x56,0x41,0x57};
    const auto installed = context->InstallInlineHook(
        HitTest, entry, static_cast<std::uint32_t>(sizeof(entry)), ObserveHit, &Original);
    Ready.store(installed, std::memory_order_release);
    return installed;
}

void UpdateEnablementLocked() noexcept {
    const bool enabled = GameplayActive && Preference && Ready.load(std::memory_order_acquire);
    if (Enabled.exchange(enabled, std::memory_order_acq_rel) != enabled) {
        ++Epoch;
        Current = {};
    }
}

void SetGameplayActive(bool active) noexcept {
    const std::lock_guard lock(SnapshotMutex);
    GameplayActive = active;
    UpdateEnablementLocked();
}

void SetPreference(bool enabled) noexcept {
    const std::lock_guard lock(SnapshotMutex);
    Preference = enabled;
    UpdateEnablementLocked();
}

// Asks for the cursor only when there is a recent tooltip to place; `cursor` is then the
// screen position this frame draws at.
bool HasFreshTooltip(POINT& cursor) noexcept {
    if (!Enabled.load(std::memory_order_acquire)) return false;
    {
        const std::lock_guard lock(SnapshotMutex);
        if (Current.text.empty() || GetTickCount64() - Current.seen > MaximumAge)
            return false;
    }
    if (!GetCursorPos(&cursor)) return false;
    const std::lock_guard lock(SnapshotMutex);
    return !Current.text.empty() && GetTickCount64() - Current.seen <= MaximumAge
        && SamePoint(Current.cursor, cursor);
}

bool HasFreshTooltip() noexcept {
    POINT cursor{};
    return HasFreshTooltip(cursor);
}

void Draw(const D2RL::PluginContext* context,
          const D2RL::ThreadService* threadService) noexcept {
    POINT screen{};
    if (!HasFreshTooltip(screen)) return;
    const auto window = GetD3D12ImGuiGameWindow();
    if (!window || GetForegroundWindow() != window) return;
    // Validate even if pickup removed the label and no further hit test runs.
    RequestValidation(context, threadService);
    const auto* viewport = ImGui::GetMainViewport();
    const std::lock_guard lock(SnapshotMutex);
    if (Current.text.empty() || GetTickCount64() - Current.seen > MaximumAge
        || !SamePoint(Current.cursor, screen)
        || !ScreenToClient(window, &screen)) return;
    const ImVec2 cursor{viewport->Pos.x + static_cast<float>(screen.x),
                        viewport->Pos.y + static_cast<float>(screen.y)};
    constexpr float padding = 8.0F;
    constexpr float maximumWrap = 480.0F;
    const float left = viewport->WorkPos.x;
    const float top = viewport->WorkPos.y;
    const float right = left + viewport->WorkSize.x;
    const float bottom = top + viewport->WorkSize.y;
    if (cursor.x < left || cursor.x >= right || cursor.y < top || cursor.y >= bottom)
        return;

    // Reserve room around the whole cursor, including when the tooltip flips
    // at a viewport edge. Clamp placement within a strip outside this area.
    const float gap = 48.0F * (std::max)(1.0F, GetDpiForWindow(window) / 96.0F);
    enum class Side { Above, Below, Left, Right };
    struct Region { Side side; float left, top, right, bottom; };
    const std::array regions{
        Region{Side::Above, left, top, right, cursor.y - gap},
        Region{Side::Below, left, cursor.y + gap, right, bottom},
        Region{Side::Left, left, top, cursor.x - gap, bottom},
        Region{Side::Right, cursor.x + gap, top, right, bottom},
    };

    auto* font = GetD3D12ImGuiLocalizedFont();
    if (!font) font = ImGui::GetFont();
    const float preferredFontSize = ImGui::GetFontSize();
    struct Layout {
        ImVec2 origin{};
        ImVec2 box{};
        float wrap{};
        float fontSize{};
        float overflow{};
    };
    const auto measure = [&](const Region& region, float fontSize, float wrapLimit) {
        const float width = region.right - region.left;
        const float height = region.bottom - region.top;
        const float wrap = (std::min)(wrapLimit, width - 2 * padding);
        if (wrap < fontSize || height < fontSize + 2 * padding) return Layout{};

        const auto textSize = font->CalcTextSizeA(
            fontSize, FLT_MAX, wrap, Current.text.c_str());
        const ImVec2 box{(std::min)(width, textSize.x + 2 * padding),
                         (std::min)(height, textSize.y + 2 * padding)};
        const float x = region.side == Side::Left ? region.right - box.x : cursor.x;
        const float y = region.side == Side::Above ? region.bottom - box.y : cursor.y;
        return Layout{
            {std::clamp(x, region.left, region.right - box.x),
             std::clamp(y, region.top, region.bottom - box.y)},
            box, wrap, fontSize, (std::max)(0.0F, textSize.y + 2 * padding - height)};
    };

    Layout layout;
    Layout overflowLayout;
    float smallestOverflow = FLT_MAX;
    for (const float scale : {1.0F, 0.9F, 0.8F, 0.7F}) {
        for (const float limit : {maximumWrap, FLT_MAX}) {
            for (const auto& region : regions) {
                const auto candidate = measure(region, preferredFontSize * scale, limit);
                if (candidate.fontSize <= 0) continue;
                if (candidate.overflow == 0) {
                    layout = candidate;
                    break;
                }
                // For overflow, keep the regular font and pick the region
                // with the least text outside the visible area.
                if (scale == 1.0F && candidate.overflow < smallestOverflow) {
                    overflowLayout = candidate;
                    smallestOverflow = candidate.overflow;
                }
            }
            if (layout.fontSize > 0) break;
        }
        if (layout.fontSize > 0) break;
    }
    if (layout.fontSize <= 0) layout = overflowLayout;
    if (layout.fontSize <= 0) return;

    // Scroll only when the complete tooltip cannot fit. Keep the panel
    // passive so the player can still click the ground item normally.
    struct OverflowScroll {
        std::uint64_t epoch{};
        std::uint32_t item{};
        POINT cursor{};
        ULONGLONG started{};
        ULONGLONG lastDraw{};
    };
    static OverflowScroll scroll;
    float offset = 0.0F;
    if (layout.overflow > 0) {
        const auto now = GetTickCount64();
        if (scroll.epoch != Epoch || scroll.item != Current.id
            || !SamePoint(scroll.cursor, Current.cursor)
            || scroll.lastDraw == 0 || now - scroll.lastDraw > MaximumAge) {
            scroll = {Epoch, Current.id, Current.cursor, now, now};
        }
        scroll.lastDraw = now;
        constexpr float pauseSeconds = 1.5F;
        const float speed = layout.fontSize * 1.5F;
        const float duration = layout.overflow / speed;
        const float elapsed = std::fmod(static_cast<float>(now - scroll.started) * 0.001F,
                                       duration + 2 * pauseSeconds);
        offset = std::clamp((elapsed - pauseSeconds) * speed, 0.0F, layout.overflow);
    } else {
        scroll = {};
    }

    auto* draw = ImGui::GetForegroundDrawList();
    const auto origin = layout.origin;
    const ImVec2 end{origin.x + layout.box.x, origin.y + layout.box.y};
    draw->AddRectFilled(origin, end, IM_COL32(15, 12, 9, 240), 3);
    draw->AddRect(origin, end, IM_COL32(164, 136, 91, 255), 3);
    const ImVec4 clip{origin.x + padding, origin.y + padding,
                      end.x - padding, end.y - padding};
    draw->AddText(font, layout.fontSize,
        {clip.x, clip.y - offset}, IM_COL32(230, 220, 196, 255),
        Current.text.c_str(), nullptr, layout.wrap, &clip);
}

} // namespace
} // namespace RuffnecKk::MapSense::GroundItemTooltip
