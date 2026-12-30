#include "panel_rectangles.hpp"

#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

#include <windows.h>

namespace RuffnecKk::MapSense::PanelRectangles {
namespace {

using D2RL::Widgets::WidgetHandle;
using WidgetResult = D2RL::Widgets::Result;

// A reading is asked for every frame; older than this, the UI thread is stuck.
constexpr std::uint64_t LifetimeMilliseconds = 250U;

const D2RL::PluginContext* Context{};
const D2RL::ThreadService* Threads{};
const D2RL::WidgetService* Widgets{};
std::atomic_bool Active{};
std::atomic_bool Queued{};
std::atomic<float> ScreenWidth{};
std::atomic<float> ScreenHeight{};

std::mutex Mutex;
std::vector<Rectangle> Published; // guarded by Mutex
std::uint64_t PublishedTick{}; // guarded by Mutex

struct Child final {
    WidgetHandle handle{};
    std::string name;
    std::string type;
};

struct ClickCatcher final {
    WidgetHandle handle{};
    WidgetHandle group{}; // the widget between it and the panel, if any
};

// The children of a panel, listed once each time the panel opens.
struct Known final {
    bool childrenUnknown{};
    bool hasClickCatcher{};
    std::vector<ClickCatcher> clickCatchers;
    bool seen{};
};

auto __cdecl AppendChild(const D2RL::PluginContext*,
                         const D2RL::Widgets::WidgetInfo* info,
                         void* userData) noexcept -> D2RL::Widgets::Visit {
    try {
        static_cast<std::vector<Child>*>(userData)->push_back(
            {info->widget, info->name, info->typeName});
        return D2RL::Widgets::Visit::Continue;
    } catch (...) {
        return D2RL::Widgets::Visit::Stop;
    }
}

auto ListChildren(WidgetHandle parent, std::vector<Child>& output) -> WidgetResult {
    output.clear();
    std::uint32_t count{};
    return Widgets->forEachChildWidget(Context, parent, AppendChild, &output, &count);
}

auto IsVisible(WidgetHandle widget) noexcept -> bool {
    D2RL::Widgets::State state{};
    return Widgets->getWidgetState(Context, widget, &state) == WidgetResult::Success
        && state.visible;
}

// False when the position is unknown; a widget without a size is a success.
auto ReadBounds(WidgetHandle widget, Rectangle& output) noexcept -> bool {
    D2RL::Widgets::LayoutRect rect{};
    rect.structSize = D2RL::Widgets::LayoutRectSize;
    if (Widgets->getWidgetLayoutRect(Context, widget, &rect) != WidgetResult::Success) return false;
    const D2RL::Widgets::Point first{rect.x, rect.y};
    const D2RL::Widgets::Point last{rect.x + rect.width, rect.y + rect.height};
    D2RL::Widgets::Point from{};
    D2RL::Widgets::Point to{};
    if (Widgets->uiToOverlayPoint(Context, &first, &from) != WidgetResult::Success
        || Widgets->uiToOverlayPoint(Context, &last, &to) != WidgetResult::Success) return false;
    output = {from.x, from.y, to.x, to.y};
    return true;
}

// Adds the click catchers among the children of `parent`.
auto LearnFrom(WidgetHandle parent, WidgetHandle group, bool nested, Known& known) -> WidgetResult {
    std::vector<Child> children;
    const auto result = ListChildren(parent, children);
    for (const auto& child : children) {
        if (child.type == "ClickCatcherWidget") {
            known.hasClickCatcher = true;
            if (child.handle != D2RL::Widgets::InvalidHandle) {
                known.clickCatchers.push_back({child.handle, group});
            }
            continue;
        }
        if (child.handle == D2RL::Widgets::InvalidHandle) continue;
        const auto before = known.clickCatchers.size();
        if (nested) (void)LearnFrom(child.handle, child.handle, false, known);
        // A plugin holds a limited number of handles.
        if (known.clickCatchers.size() == before) (void)Widgets->releaseHandle(Context, child.handle);
    }
    return result;
}

auto Learn(const Child& root) -> Known {
    Known known{};
    known.childrenUnknown = LearnFrom(root.handle, D2RL::Widgets::InvalidHandle,
        HasNestedClickCatchers(root.type), known) != WidgetResult::Success;
    return known;
}

void __cdecl ReadOnUi(const D2RL::PluginContext*, void*) noexcept {
    struct Reset final {
        ~Reset() { Queued.store(false, std::memory_order_release); }
    } reset;
    if (!Active.load(std::memory_order_acquire)) return;
    try {
        static std::vector<Child> roots; // UI thread
        static std::unordered_map<WidgetHandle, Known> open; // UI thread
        if (ListChildren(D2RL::Widgets::InvalidHandle, roots) != WidgetResult::Success) return;
        const auto width = ScreenWidth.load(std::memory_order_relaxed);
        const auto height = ScreenHeight.load(std::memory_order_relaxed);
        std::vector<Rectangle> covered;
        for (auto& [handle, known] : open) known.seen = false;
        for (const auto& root : roots) {
            if (root.handle == D2RL::Widgets::InvalidHandle || IsIgnored(root.name)
                || !IsVisible(root.handle)) continue;
            auto found = open.find(root.handle);
            if (found == open.end()) found = open.emplace(root.handle, Learn(root)).first;
            auto& known = found->second;
            known.seen = true;
            Panel panel{
                .name = root.name,
                .type = root.type,
                .childrenUnknown = known.childrenUnknown,
                .hasClickCatcher = known.hasClickCatcher,
            };
            // An unknown position must not read as "nothing here": keep the last
            // reading, which expires.
            if (IsPanel(panel) && !ReadBounds(root.handle, panel.bounds)) return;
            for (const auto& catcher : known.clickCatchers) {
                if (!IsVisible(catcher.handle) || (catcher.group != D2RL::Widgets::InvalidHandle
                    && !IsVisible(catcher.group))) continue;
                if (!ReadBounds(catcher.handle, panel.clickCatchers.emplace_back())) return;
            }
            AddCovered(panel, width, height, covered);
        }
        std::erase_if(open, [](const auto& entry) { return !entry.second.seen; });
        const std::lock_guard lock(Mutex);
        Published.swap(covered);
        PublishedTick = GetTickCount64();
    } catch (...) {
        // The last reading expires.
    }
}

} // namespace

void Initialize(const D2RL::PluginContext* context,
                const D2RL::ThreadService* threads) noexcept {
    {
        const std::lock_guard lock(Mutex);
        PublishedTick = 0U;
    }
    // The loader discards a queued reading when the plugin unloads.
    Queued.store(false, std::memory_order_release);
    const D2RL::WidgetService* service{};
    if (context == nullptr || threads == nullptr || threads->runOnUiThread == nullptr
        || context->QueryService(&service) != D2RL::ServiceQueryResult::Success
        || !D2RL::HasWidgetServiceField(service, D2RL::WidgetServiceUiToOverlayPointFieldEnd)) {
        if (context != nullptr) {
            context->LogWarn("MapSense: D2RLoader's WidgetService has no panel positions; the map drawing hides while one of the game's panels is open.");
        }
        return;
    }
    Context = context;
    Threads = threads;
    Widgets = service;
    Active.store(true, std::memory_order_release);
}

// The services stay set: a reading that is already queued checks Active.
void Shutdown() noexcept {
    Active.store(false, std::memory_order_release);
}

void Request(float screenWidth, float screenHeight) noexcept {
    if (!Active.load(std::memory_order_acquire)) return;
    ScreenWidth.store(screenWidth, std::memory_order_relaxed);
    ScreenHeight.store(screenHeight, std::memory_order_relaxed);
    if (Queued.exchange(true, std::memory_order_acq_rel)) return;
    if (Threads->runOnUiThread(Context, ReadOnUi, nullptr) != D2RL::Threads::Result::Success) {
        Queued.store(false, std::memory_order_release);
    }
}

auto Collect(std::vector<Rectangle>& output) -> bool {
    const std::lock_guard lock(Mutex);
    if (PublishedTick == 0U || GetTickCount64() - PublishedTick > LifetimeMilliseconds) return false;
    output.insert(output.end(), Published.begin(), Published.end());
    return true;
}

} // namespace RuffnecKk::MapSense::PanelRectangles
