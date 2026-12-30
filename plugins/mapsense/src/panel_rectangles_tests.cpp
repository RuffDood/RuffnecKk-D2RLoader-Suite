// Reads a simulated set of widgets through the services MapSense uses in game.
#include "panel_rectangles.hpp"

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

using namespace RuffnecKk::MapSense;
using namespace D2RL::Widgets;
using PanelRectangles::Rectangle;

namespace {
int Failures{};
void Check(bool value, const char* expression, int line) {
    if (!value) {
        std::cerr << "FAIL " << line << ": " << expression << '\n';
        ++Failures;
    }
}
#define CHECK(value) Check(static_cast<bool>(value), #value, __LINE__)

struct Widget final {
    WidgetHandle parent{};
    std::string type;
    std::string name;
    Rectangle bounds{};
    bool visible{true};
};

std::vector<Widget> Tree; // a widget's handle is its index plus one
Result BoundsResult{Result::Success};
bool RunQueued{true};

auto Add(WidgetHandle parent, const char* type, const char* name, Rectangle bounds = {}) -> WidgetHandle {
    Tree.push_back({parent, type, name, bounds});
    return Tree.size();
}

auto __cdecl ForEachChild(const D2RL::PluginContext* context, WidgetHandle parent,
                          ChildWidgetCallback callback, void* userData, std::uint32_t* count) noexcept -> Result {
    for (std::size_t index = 0; index < Tree.size(); ++index) {
        if (Tree[index].parent != parent) continue;
        WidgetInfo info{};
        info.widget = index + 1U;
        info.parent = parent;
        std::snprintf(info.typeName, sizeof(info.typeName), "%s", Tree[index].type.c_str());
        std::snprintf(info.name, sizeof(info.name), "%s", Tree[index].name.c_str());
        ++*count;
        if (callback(context, &info, userData) == Visit::Stop) break;
    }
    return Result::Success;
}
auto __cdecl GetState(const D2RL::PluginContext*, WidgetHandle handle, State* state) noexcept -> Result {
    state->visible = Tree[handle - 1U].visible;
    return Result::Success;
}
auto __cdecl GetLayoutRect(const D2RL::PluginContext*, WidgetHandle handle, LayoutRect* rect) noexcept -> Result {
    const auto& area = Tree[handle - 1U].bounds;
    rect->x = area.left;
    rect->y = area.top;
    rect->width = area.right - area.left;
    rect->height = area.bottom - area.top;
    return BoundsResult;
}
auto __cdecl ToOverlay(const D2RL::PluginContext*, const Point* in, Point* out) noexcept -> Result {
    *out = *in;
    return Result::Success;
}
auto __cdecl Release(const D2RL::PluginContext*, WidgetHandle) noexcept -> Result { return Result::Success; }

auto __cdecl RunOnUi(const D2RL::PluginContext* context, D2RL::Threads::Callback callback,
                     void* userData) noexcept -> D2RL::Threads::Result {
    if (RunQueued) callback(context, userData);
    return D2RL::Threads::Result::Success;
}

D2RL::WidgetService Widgets{};
D2RL::ThreadService Threads{};
D2RL::PluginApi Api{};
D2RL::PluginContext Context{};

auto __cdecl Query(const D2RL::PluginContext*, D2RL::ServiceId id, std::uint32_t,
                   const void** service) noexcept -> D2RL::ServiceQueryResult {
    if (id != D2RL::ServiceId::Widget) return D2RL::ServiceQueryResult::UnknownService;
    *service = &Widgets;
    return D2RL::ServiceQueryResult::Success;
}

// Opens MapSense's reader over an empty tree, with every earlier panel closed.
void Start() {
    Tree.clear();
    BoundsResult = Result::Success;
    RunQueued = true;
    PanelRectangles::Request(1280.0F, 720.0F);
    PanelRectangles::Shutdown();
    PanelRectangles::Initialize(&Context, &Threads);
}

auto Read(std::vector<Rectangle>& areas) -> bool {
    areas.clear();
    PanelRectangles::Request(1280.0F, 720.0F);
    return PanelRectangles::Collect(areas);
}

auto Covers(const std::vector<Rectangle>& areas, float x, float y) -> bool {
    return std::any_of(areas.begin(), areas.end(), [&](const Rectangle& area) {
        return x >= area.left && x < area.right && y >= area.top && y < area.bottom;
    });
}

constexpr Rectangle Screen{0.0F, 0.0F, 1280.0F, 720.0F};
constexpr Rectangle LeftSide{79.0F, 69.0F, 466.0F, 571.0F};

void CheckPanelOpensAndCloses() {
    Start();
    std::vector<Rectangle> areas;
    CHECK(Read(areas) && areas.empty());
    const auto panel = Add(InvalidHandle, "WaypointsPanel", "WaypointsPanel", LeftSide);
    Add(panel, "ClickCatcherWidget", "click_catcher", LeftSide);
    CHECK(Read(areas) && Covers(areas, 100.0F, 100.0F) && !Covers(areas, 500.0F, 100.0F));
    Tree[panel - 1U].visible = false;
    CHECK(Read(areas) && areas.empty());
}

// The art beside the panels has its click catchers one level down, one group a side.
void CheckSideArt() {
    Start();
    std::vector<Rectangle> areas;
    const auto borders = Add(InvalidHandle, "BordersPanel", "PanelBordersPanel", Screen);
    const auto left = Add(borders, "Panel", "LeftAnchor");
    const auto leftCatcher = Add(left, "ClickCatcherWidget", "LeftClickCatcher", {0.0F, 0.0F, 318.0F, 720.0F});
    const auto right = Add(borders, "Panel", "RightAnchor");
    Add(right, "ClickCatcherWidget", "RightClickCatcher", {962.0F, 0.0F, 1280.0F, 720.0F});
    Tree[right - 1U].visible = false;
    CHECK(Read(areas) && Covers(areas, 20.0F, 700.0F));
    CHECK(!Covers(areas, 640.0F, 360.0F) && !Covers(areas, 1270.0F, 20.0F));
    Tree[leftCatcher - 1U].visible = false;
    CHECK(Read(areas) && areas.empty());
}

void CheckHelpScreen() {
    Start();
    std::vector<Rectangle> areas;
    const auto help = Add(InvalidHandle, "HelpPanel", "HelpPanel", Screen);
    const auto background = Add(help, "RectangleWidget", "TransparentBG", Screen);
    Add(background, "ClickCatcherWidget", "catcher", Screen);
    CHECK(Read(areas) && Covers(areas, 640.0F, 360.0F));
}

// Other widgets may hold a click catcher deeper down without covering the map.
void CheckNestedCatcherElsewhere() {
    Start();
    std::vector<Rectangle> areas;
    const auto wheel = Add(InvalidHandle, "EmoteWheelPanel", "EmoteWheelPanel", Screen);
    const auto group = Add(wheel, "Widget", "Wheel", Screen);
    Add(group, "ClickCatcherWidget", "catcher", Screen);
    CHECK(Read(areas) && areas.empty());
}

void CheckUnknownPositionIsNotAnEmptyReading() {
    Start();
    std::vector<Rectangle> areas;
    const auto panel = Add(InvalidHandle, "WaypointsPanel", "WaypointsPanel", LeftSide);
    Add(panel, "ClickCatcherWidget", "click_catcher", LeftSide);
    BoundsResult = Result::Unavailable;
    CHECK(!Read(areas) && areas.empty());
    BoundsResult = Result::Success;
    CHECK(Read(areas) && Covers(areas, 100.0F, 100.0F));
}

// The loader discards a queued reading when the plugin unloads.
void CheckRestartAfterDiscardedReading() {
    Start();
    std::vector<Rectangle> areas;
    RunQueued = false;
    CHECK(!Read(areas));
    Start();
    CHECK(Read(areas));
}

void CheckRefusedServices() {
    PanelRectangles::Shutdown();
    std::vector<Rectangle> areas;
    Widgets.serviceSize = D2RL::WidgetServiceUiToOverlayPointFieldEnd - 1U;
    Start();
    CHECK(!Read(areas));
    Widgets.serviceSize = D2RL::WidgetServiceSize;
}
} // namespace

int main() {
    Widgets.serviceSize = D2RL::WidgetServiceSize;
    Widgets.serviceVersion = D2RL::WidgetService::AbiVersion;
    Widgets.forEachChildWidget = ForEachChild;
    Widgets.getWidgetState = GetState;
    Widgets.getWidgetLayoutRect = GetLayoutRect;
    Widgets.uiToOverlayPoint = ToOverlay;
    Widgets.releaseHandle = Release;
    Threads.serviceSize = sizeof(Threads);
    Threads.serviceVersion = D2RL::ThreadService::AbiVersion;
    Threads.runOnUiThread = RunOnUi;
    Api.apiSize = D2RL::PluginApiSize;
    Api.queryService = Query;
    Context.contextSize = sizeof(Context);
    Context.api = &Api;
    CheckPanelOpensAndCloses();
    CheckSideArt();
    CheckHelpScreen();
    CheckNestedCatcherElsewhere();
    CheckUnknownPositionIsNotAnEmptyReading();
    CheckRestartAfterDiscardedReading();
    CheckRefusedServices();
    if (Failures == 0) std::cout << "panel rectangles: all checks passed\n";
    return Failures == 0 ? 0 : 1;
}
