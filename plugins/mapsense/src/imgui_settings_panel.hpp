#pragma once

#include "drop_markers.hpp"
#include "drop_menu.hpp"
#include "mapsense_config.hpp"
#if defined(RUFFNECKK_MAPSENSE_ENABLE_GPS_ROUTE_DIAGNOSTICS) \
    && RUFFNECKK_MAPSENSE_ENABLE_GPS_ROUTE_DIAGNOSTICS
#include "gps_route_artifact.hpp"
#endif

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace RuffnecKk::MapSense {

enum class ImGuiSettingsAction : std::uint8_t {
    ToggleRevealMap,
    ToggleRevealOnlyMapLabels,
};

using ImGuiSettingsActionCallback = void (*)(ImGuiSettingsAction) noexcept;

// Describes the complete screen-space region owned by the panel this frame.
// Input routing can use Contains() to keep mouse messages inside that region
// from reaching D2R.
struct ImGuiSettingsBounds {
    bool visible{};
    bool expanded{};
    bool saveRequested{};
    float left{};
    float top{};
    float right{};
    float bottom{};

    [[nodiscard]] auto Contains(float x, float y) const noexcept -> bool {
        return visible
            && x >= left
            && x < right
            && y >= top
            && y < bottom;
    }
};

// Drop Markers list state kept between frames (#1173): the search text and the
// rows it shows.
struct DropMenuState final {
    char search[96]{};
    std::string shownNeedle{};
    const DropRow* shownRows{};
    std::size_t shownRowCount{};
    bool shownValid{};
    std::vector<std::size_t> shown{};
    // The unfolded rows of "Name items before identification" (#1174), built
    // from `expandedFrom` when the switch is on.
    std::vector<DropRow> expanded{};
    const DropRow* expandedFrom{};
    std::size_t expandedFromCount{};
    bool expandedValid{};
};

// Where a test finds the controls of the list. `column` is 0 for the item
// name, 1 for All, 2 for Chat line, 3 for Pop-up Text, 4 for Light Beams; an
// empty `rowId` is the header.
struct DropMenuCell final {
    std::string rowId{};
    int column{};
    float x{};
    float y{};
};

struct DropMenuProbe final {
    std::vector<DropMenuCell> cells{};
    float searchX{};
    float searchY{};
    // The centre of the "Name items before identification" box.
    float switchX{};
    float switchY{};
    // The centre of the "Enable Drop Markers" box.
    float enabledX{};
    float enabledY{};
};

// The Drop Markers list: a search box, then one row per item row the search
// shows, with All, Chat line, Pop-up Text and Light Beams ticks. A column
// header ticks or unticks that column for exactly the rows shown. Returns true
// when a tick changed (the caller queues the save).
[[nodiscard]] auto DrawDropMarkersSection(
    DropsOptions& drops,
    std::span<const DropRow> rows,
    DropPillarAvailability pillarAvailability,
    DropMenuState& state,
    DropMenuProbe* probe = nullptr) noexcept -> bool;

// Draws the persistent MapSense launcher or its expanded settings panel.
// Closing the expanded window collapses it back to the launcher.
// A new session closes the panel and resets its sections on the render thread.
[[nodiscard]] auto DrawImGuiSettingsPanel(
    Config& config,
    bool& expanded,
    std::uint64_t sessionGeneration,
    bool revealMapEnabled,
    bool revealOnlyMapLabelsEnabled,
    float menuScale,
    ImGuiSettingsActionCallback actionCallback
#if defined(RUFFNECKK_MAPSENSE_ENABLE_GPS_ROUTE_DIAGNOSTICS) \
    && RUFFNECKK_MAPSENSE_ENABLE_GPS_ROUTE_DIAGNOSTICS
    , std::array<const char*, NavigationLineKindCount> gpsRouteStatuses
#endif
    , std::span<const DropRuneRow> dropRunes = {}
    , DropPillarAvailability dropPillarAvailability
        = DropPillarAvailability::Available
    ) noexcept
    -> ImGuiSettingsBounds;

} // namespace RuffnecKk::MapSense
