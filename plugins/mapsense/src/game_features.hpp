#pragma once

// MapSense's user-facing features and the game code each one really needs (MapSense Fork,
// stage 5). The table features (game_patterns.h, from patterns/patterns.toml) are what the code
// checks; a user feature is available when every table feature it needs was found. A missing
// site therefore switches off only the user features that depend on it - never the plugin, and
// never an unrelated feature. game_sites.cpp logs one line per user feature at load;
// game_features_tests.cpp checks this map against the game dumps.
//
// Why each dependency is there (the code paths that use those sites):
// - automap_pass: MapSense's automap hook (RenderAutomapUnit) and its per-frame player pass
//   (player, level id, town, client position, automap projection). Monster and missile markers,
//   the POI/object collection and the navigation projection all run inside that pass.
// - level_view / rooms / atlas: the reveal engine's current-level view and level-init hook, its
//   room materialization, and its automap layer publication.
// - Labels and Reveal Map also need the POI runtime (the atlas provider starts only with it) and
//   a known DRLG seed initializer: MapSense's seed hook (seed_selector sites), or - at run time
//   only - the local map provider's (reveal_engine.cpp SeedInitializerKnown).

#include "game_patterns.h"

#include <cstdint>

namespace RuffnecKk::MapSense::GameFeatures {

namespace Table = ::mapsense_patterns;

enum class User : int {
    RevealMap,       // Reveal Map (helper atlas + native automap publication)
    AutomapLabels,   // localized automap labels (label layers)
    ObjectsAndPoi,   // data-driven object markers and POI
    MonsterMarkers,
    MissileMarkers,
    Navigation,      // navigation targets, Direct and GPS lines
    PanelState,      // native panel occlusion
    SeedPicker,      // map seed selector hooks
    SeedDropdownArt, // the seed picker's native dropdown art
    SFillLocation,   // sFillLocation diagnostic suppression
    ItemTooltip,     // ground item tooltip
    CollisionProbe,  // GPS collision probe (diagnostic builds)
    Count
};

[[nodiscard]] constexpr auto Bit(Table::Feature feature) noexcept -> std::uint64_t {
    return std::uint64_t{1} << feature;
}

struct UserInfo final {
    const char* name;
    std::uint64_t needs; // table features
};

inline constexpr UserInfo kUser[static_cast<int>(User::Count)] = {
    {"Reveal Map", Bit(Table::Feature_level_view) | Bit(Table::Feature_rooms) | Bit(Table::Feature_atlas)
        | Bit(Table::Feature_automap_pass) | Bit(Table::Feature_poi) | Bit(Table::Feature_seed_selector)},
    {"automap labels", Bit(Table::Feature_level_view) | Bit(Table::Feature_atlas)
        | Bit(Table::Feature_automap_pass) | Bit(Table::Feature_poi) | Bit(Table::Feature_seed_selector)},
    {"objects and POI", Bit(Table::Feature_automap_pass) | Bit(Table::Feature_poi)},
    {"monster markers", Bit(Table::Feature_automap_pass) | Bit(Table::Feature_monsters)},
    {"missile markers", Bit(Table::Feature_automap_pass) | Bit(Table::Feature_missiles)},
    {"navigation", Bit(Table::Feature_automap_pass) | Bit(Table::Feature_navigation)
        | Bit(Table::Feature_level_view) | Bit(Table::Feature_rooms)},
    {"native panel state", Bit(Table::Feature_ui_state)},
    {"map seed picker", Bit(Table::Feature_seed_selector)},
    {"seed dropdown art", Bit(Table::Feature_seed_selector) | Bit(Table::Feature_dropdown_art)},
    {"sFillLocation suppression", Bit(Table::Feature_sfilllocation)},
    {"ground item tooltip", Bit(Table::Feature_item_tooltip)},
    {"GPS collision probe", Bit(Table::Feature_collision_probe) | Bit(Table::Feature_level_view)
        | Bit(Table::Feature_rooms)},
};

// missing: bit n = table feature n has a site that was not found (game_patterns::MissingFeatures).
[[nodiscard]] constexpr auto Available(User feature, std::uint64_t missing) noexcept -> bool {
    return (kUser[static_cast<int>(feature)].needs & missing) == 0;
}

} // namespace RuffnecKk::MapSense::GameFeatures
