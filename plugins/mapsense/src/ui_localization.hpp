#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace D2RL {
struct PluginContext;
}

namespace RuffnecKk::MapSense {

// D2R ships separate European and Latin-American Spanish locales. MapSense's
// neutral Spanish wording is intentionally shared by both, so the two
// identical D2R defense fingerprints do not need an unsafe heuristic.
enum class UiLanguage : std::uint8_t {
    English,
    TraditionalChinese,
    German,
    Spanish,
    French,
    Italian,
    Korean,
    Polish,
    Japanese,
    BrazilianPortuguese,
    Russian,
    SimplifiedChinese,
    Count,
};

enum class UiTextId : std::uint16_t {
    Open,
    OpenOff,
    Collapse,
    EnableMapSense,
    Appearance,
    MenuTheme,
    InterfaceScale,
    Automatic,
    MapAndReveal,
    RevealMap,
    RevealOnlyMapLabels,
    AdditionsOpacity,
    Monsters,
    ShowMonsters,
    Normal,
    Minion,
    Champion,
    Unique,
    SuperUniqueBoss,
    Immunities,
    ShowImmunities,
    IndicatorSize,
    HaloThickness,
    Colors,
    Missiles,
    ShowMissiles,
    Fire,
    Cold,
    ColdIce,
    Lightning,
    Poison,
    Physical,
    Magic,
    Objects,
    ShowAutomapObjects,
    ExitLabels,
    ShowExitLabels,
    WaypointLabels,
    ShowWaypointLabels,
    ShrineLabels,
    ShowShrineLabels,
    Chests,
    ShowChests,
    MarkerSize,
    LockedLockColor,
    TrappedLockColor,
    SpecialChests,
    ShowSpecialChests,
    ArmorRacks,
    ShowArmorRacks,
    WeaponRacks,
    ShowWeaponRacks,
    Navigation,
    LineThickness,
    Waypoint,
    WaypointLine,
    MainProgression,
    MainProgressionLine,
    QuestTargets,
    QuestTargetLine,
    CustomLevels,
    CustomLevelLines,
    CustomTomlHint,
    LineColor,
    DirectLines,
    RunWalkGpsLines,
    TeleportGpsLines,
    GpsUnavailable,
    GpsWaitingForDestination,
    GpsCalculating,
    GpsNoRoute,
    GpsRouteReady,
    Shape,
    PlayerCross,
    Dot,
    Style,
    ColoredI,
    SplitHalo,
    Color,
    Size,
    Thickness,
    Names,
    ShowNames,
    NameSize,
    NameColor,
    TextSize,
    TextColor,
    MarkerColor,
    ThemeSanctuaryGold,
    ThemeHellfire,
    ThemeHoradricSand,
    ThemeArcaneSanctuary,
    ThemeTristramMoon,
    ThemeKurastJade,
    ThemeNecromancerBone,
    ThemeHarrogathFrost,
    ThemeBloodMoor,
    ThemeHighContrast,
    AdaptModShortcuts,
    TownShortcutRoutes,
    DropMarkers,
    DropRune,
    DropChatLine,
    DropPopup,
    DropNoRunes,
    // A pattern with one "{item}" slot for the game's localized item name.
    DropDroppedLine,
    // Pillar column (#1172): header, its tooltip, and the two reasons it is
    // greyed out.
    DropPillar,
    DropPillarTooltip,
    DropPillarRoutineUnverified,
    DropPillarLegacyGraphics,
    // Items list (#1173): the first column, the search box hint, the All
    // column, the rarity-and-base row names (one "{base}" slot each), and the
    // empty search result.
    DropItem,
    DropSearchHint,
    DropAll,
    DropUniqueBase,
    DropSetBase,
    DropNoMatches,
    // The "Name items before identification" switch (#1174) and its tooltip.
    DropNameItems,
    DropNameItemsTooltip,
    DropEnabled,
    // Map seed picker on the character screen. SeedValueLine has one "{seed}"
    // slot. The SeedError rows are the Add Seed dialog's refusals. SeedTitle sits
    // in a 160-unit box beside the picker: keep it to about eight letters.
    SeedTitle,
    SeedOff,
    SeedValueLine,
    SeedCopy,
    SeedClose,
    SeedNotCaptured,
    SeedEnterGame,
    SeedDeleteTitle,
    SeedDelete,
    SeedCancel,
    SeedAddTitle,
    SeedHelpTooltip,
    SeedName,
    SeedValueLabel,
    SeedNameHint,
    SeedValueHint,
    SeedAdd,
    SeedErrorUnavailable,
    SeedErrorNameMissing,
    SeedErrorNameTooLong,
    SeedErrorNameReserved,
    SeedErrorNameInvalid,
    SeedErrorValueInvalid,
    SeedErrorListFull,
    SeedErrorDuplicate,
    SeedErrorSave,
    // Ground Item Tooltips section, Map Marker column and marker shapes.
    GroundItemTooltips,
    GroundItemTooltipsEnable,
    GroundItemTooltipsHint,
    DropMapMarker,
    DropMapMarkerTooltip,
    DropMarkerStyles,
    DropMarkerRunes,
    DropMarkerMisc,
    DropMarkerUniques,
    DropMarkerSets,
    ShapeTriangle,
    ShapeDiamond,
    ShapeStar,
    ShapeHexagon,
    Count,
};

[[nodiscard]] auto DetectUiLanguageFromFingerprint(
    std::string_view defenseFormat) noexcept -> UiLanguage;

// Uses D2RLoader's existing localization service only. It adds no native hook,
// RVA, mod string-table dependency, or user-facing configuration file.
[[nodiscard]] auto RefreshUiLanguage(
    const D2RL::PluginContext* context) noexcept -> bool;
void ResetUiLanguage() noexcept;
[[nodiscard]] auto CurrentUiLanguage() noexcept -> UiLanguage;
[[nodiscard]] auto UiLanguageCode(UiLanguage language) noexcept
    -> std::string_view;
[[nodiscard]] auto UiText(
    UiTextId id,
    UiLanguage language) noexcept -> const char*;
[[nodiscard]] auto UiText(UiTextId id) noexcept -> const char*;
[[nodiscard]] auto UiLocalizationCatalogIsComplete() noexcept -> bool;

inline constexpr auto UiLanguageCount =
    static_cast<std::size_t>(UiLanguage::Count);
inline constexpr auto UiTextCount = static_cast<std::size_t>(UiTextId::Count);

} // namespace RuffnecKk::MapSense
