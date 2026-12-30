#pragma once

#include "map_occluders.hpp"

#include <D2RLPlugin/api.h>

#include <cstdint>
#include <string_view>
#include <vector>

// Where the open panels are on screen. MapSense cuts its map drawing out of
// these rectangles, so any layout works: mouse or controller, legacy graphics,
// a mod's wider panel, a plugin's own panel.
namespace RuffnecKk::MapSense::PanelRectangles {

using MapOccluders::Rectangle;

// What one visible top-level widget reports, in overlay pixels. An unusable
// rectangle is empty.
struct Panel final {
    std::string_view name;
    std::string_view type;
    // The loader cannot list the children, for example when two share a name.
    bool childrenUnknown{};
    // It has a ClickCatcherWidget, visible or not.
    bool hasClickCatcher{};
    Rectangle bounds{};
    // Its visible ClickCatcherWidgets.
    std::vector<Rectangle> clickCatchers;
};

[[nodiscard]] constexpr auto Usable(const Rectangle& area) noexcept -> bool {
    return area.right > area.left && area.bottom > area.top;
}

// Top-level widgets that never hide the map: the health and mana bar and the
// other HUD parts, the automap, the loading screen, and MapSense's own widgets.
[[nodiscard]] constexpr auto IsIgnored(std::string_view name) noexcept -> bool {
    return name.starts_with("HUD") || name == "AutoMap" || name == "LoadScreenPanel"
        || name.starts_with("ruffneckk-mapsense/");
}

// These keep their click catchers one level down: the art beside the side panels
// has a group for each side, and the Help screen has one on its background.
[[nodiscard]] constexpr auto HasNestedClickCatchers(std::string_view type) noexcept -> bool {
    return type == "BordersPanel" || type == "HelpPanel";
}

[[nodiscard]] constexpr auto IsPanel(const Panel& panel) noexcept -> bool {
    return panel.hasClickCatcher || panel.childrenUnknown || panel.type == "CharacterStatsPanel";
}

// Adds the areas where `panel` hides the map. The game gives its panels a
// ClickCatcherWidget, which stops clicks from reaching the world; labels and
// counters have none. The character sheet counts by its type, since the loader
// cannot always list its children.
// Bounds that fill the screen are a container, not the panel's artwork.
inline void AddCovered(const Panel& panel, float screenWidth, float screenHeight,
                       std::vector<Rectangle>& output) {
    if (IsIgnored(panel.name)) return;
    if (panel.type == "ControllerOverlayPanel") {
        // With a controller, the game darkens the whole screen behind its panels.
        output.push_back({0.0F, 0.0F, screenWidth, screenHeight});
        return;
    }
    if (!IsPanel(panel)) return;
    for (const auto& area : panel.clickCatchers) {
        if (Usable(area)) output.push_back(area);
    }
    const auto fillsScreen = panel.bounds.left <= 1.0F && panel.bounds.top <= 1.0F
        && panel.bounds.right >= screenWidth - 1.0F
        && panel.bounds.bottom >= screenHeight - 1.0F;
    if (Usable(panel.bounds) && !fillsScreen) output.push_back(panel.bounds);
}

// Without WidgetService's bounds, Collect always fails.
void Initialize(const D2RL::PluginContext* context,
                const D2RL::ThreadService* threads) noexcept;
void Shutdown() noexcept;

// Asks for a new reading on the UI thread. Any thread, once per frame.
void Request(float screenWidth, float screenHeight) noexcept;

// Appends the last reading to `output`. False without a recent one. A reading
// where the position of an open panel is unknown does not count.
[[nodiscard]] auto Collect(std::vector<Rectangle>& output) -> bool;

} // namespace RuffnecKk::MapSense::PanelRectangles
