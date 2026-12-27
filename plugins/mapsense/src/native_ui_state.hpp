#pragma once

#include <D2RLPlugin/api.h>

#include <cstdint>

namespace RuffnecKk::MapSense {

// Bit positions of MapSense's own panel mask. They keep the numbers of D2R's
// native interface states, so the bits below compare with older logs. Other
// native states (HUD buttons and so on) no longer appear.
inline constexpr std::uint32_t NativeUiQuestPanelState = 14U;
inline constexpr std::uint32_t NativeUiGameStateMask =
    std::uint32_t{1U} << 0U;
inline constexpr std::uint32_t NativeUiAutomapStateMask =
    std::uint32_t{1U} << 10U;

// MapSense-owned map pixels may be submitted only while PanelService reports
// both a game and the open automap. A level change can keep both set, so this
// is not a loading-screen guard.
[[nodiscard]] constexpr auto IsNativeGameplayAutomapFrame(
        std::uint32_t activeMask) noexcept -> bool {
    constexpr auto requiredMask = NativeUiGameStateMask
        | NativeUiAutomapStateMask;
    return (activeMask & requiredMask) == requiredMask;
}

[[nodiscard]] constexpr auto ShouldDrawMapSenseOwnedVisualFrame(
        bool gameplayReady,
        std::uint32_t activeMask,
        bool localPlayerAlive) noexcept -> bool {
    return gameplayReady
        && IsNativeGameplayAutomapFrame(activeMask)
        && localPlayerAlive;
}

[[nodiscard]] constexpr auto ShouldDrawMapSenseSettingsMenu(
        bool gameplayReady,
        bool) noexcept -> bool {
    // Native panels never make the MapSense launcher disappear. The second
    // argument is explicit so this exception remains covered by policy tests.
    return gameplayReady;
}

[[nodiscard]] constexpr auto ShouldDrawMapSenseOwnedMapOverlay(
        bool gameplayReady,
        bool) noexcept -> bool {
    // Side panels constrain map pixels later. They must not make all MapSense
    // content disappear from the free region.
    return gameplayReady;
}

enum class NativeUiMapPanelCoverage : std::uint8_t {
    None,
    Left,
    Right,
    Full,
};

struct NativeUiMapHorizontalClip final {
    std::int32_t left{};
    std::int32_t right{};
    NativeUiMapPanelCoverage coverage{NativeUiMapPanelCoverage::None};
};

// The stash (BankExpansionLayout, pd2rX's Compendium included) asserts state
// 0x18 beside Player Inventory: live pd2rX and My Reimagined runs log
// active-mask 0x21100403 on OpenPanel BankExpansionLayout (BRODIABLO/Diablo#1162).
inline constexpr std::uint32_t NativeUiStashPanelState = 24U;

inline constexpr std::uint32_t NativeUiLeftPanelStateMask =
    (std::uint32_t{1U} << 2U)  // Character Stats
    | (std::uint32_t{1U} << NativeUiQuestPanelState) // Quest Log
    | (std::uint32_t{1U} << NativeUiStashPanelState); // Stash

inline constexpr std::uint32_t NativeUiRightPanelStateMask =
    (std::uint32_t{1U} << 1U)  // Player Inventory
    | (std::uint32_t{1U} << 4U); // Skill Tree

// No single full-screen state is promoted from inference alone. Add one here
// only after a current-build runtime witness proves that it can coexist with
// the native automap and must cover every MapSense map pixel.
inline constexpr std::uint32_t NativeUiFullPanelStateMask = 0U;

inline constexpr std::uint32_t NativeUiKnownPanelStateMask =
    NativeUiLeftPanelStateMask
    | NativeUiRightPanelStateMask
    | NativeUiFullPanelStateMask;

// Every other stock panel is diagnostic-only: treating one as a full-screen
// panel without proof would make MapSense disappear behind it.
[[nodiscard]] constexpr auto StockPanelBit(
        D2RL::Panels::StockPanel panel) noexcept -> std::uint64_t {
    return std::uint64_t{1U} << static_cast<std::uint32_t>(panel);
}

inline constexpr std::uint64_t NativeUiMappedStockPanels =
    StockPanelBit(D2RL::Panels::StockPanel::PlayerInventory)
    | StockPanelBit(D2RL::Panels::StockPanel::CharacterSheet)
    | StockPanelBit(D2RL::Panels::StockPanel::SkillTree)
    | StockPanelBit(D2RL::Panels::StockPanel::Stash)
    | StockPanelBit(D2RL::Panels::StockPanel::QuestLog)
    | StockPanelBit(D2RL::Panels::StockPanel::Automap);

[[nodiscard]] constexpr auto NativeUiOtherStockPanels(
        std::uint64_t openStockPanels) noexcept -> std::uint64_t {
    return openStockPanels & ~NativeUiMappedStockPanels;
}

// Translates PanelService's published UI state to MapSense's mask.
[[nodiscard]] constexpr auto NativeUiStateMask(
        D2RL::Panels::UiMode mode,
        std::uint64_t openStockPanels) noexcept -> std::uint32_t {
    using D2RL::Panels::StockPanel;
    const auto bit = [openStockPanels](
            StockPanel panel, std::uint32_t state) constexpr noexcept {
        return (openStockPanels & StockPanelBit(panel)) != 0U
            ? std::uint32_t{1U} << state
            : std::uint32_t{};
    };
    return (mode == D2RL::Panels::UiMode::Game ? NativeUiGameStateMask : 0U)
        | bit(StockPanel::PlayerInventory, 1U)
        | bit(StockPanel::CharacterSheet, 2U)
        | bit(StockPanel::SkillTree, 4U)
        | bit(StockPanel::Automap, 10U)
        | bit(StockPanel::QuestLog, NativeUiQuestPanelState)
        | bit(StockPanel::Stash, NativeUiStashPanelState);
}

[[nodiscard]] constexpr auto ClassifyNativeUiMapPanelCoverage(
        std::uint32_t activeMask) noexcept -> NativeUiMapPanelCoverage {
    if ((activeMask & NativeUiFullPanelStateMask) != 0U) {
        return NativeUiMapPanelCoverage::Full;
    }

    const auto hasLeft = (activeMask & NativeUiLeftPanelStateMask) != 0U;
    const auto hasRight = (activeMask & NativeUiRightPanelStateMask) != 0U;
    if (hasLeft && hasRight) return NativeUiMapPanelCoverage::Full;
    if (hasLeft) return NativeUiMapPanelCoverage::Left;
    if (hasRight) return NativeUiMapPanelCoverage::Right;
    return NativeUiMapPanelCoverage::None;
}

// While the Quest Log is open, D2R's local-player automap pass stops
// refreshing. The last value-only projection may be kept then, but only while
// the automap is still open and no panel covers the other half.
[[nodiscard]] constexpr auto ShouldRetainNativeAutomapProjectionForQuest(
        std::uint32_t activeMask) noexcept -> bool {
    return (activeMask & NativeUiAutomapStateMask) != 0U
        && (activeMask & (std::uint32_t{1U} << NativeUiQuestPanelState)) != 0U
        && ClassifyNativeUiMapPanelCoverage(activeMask)
            == NativeUiMapPanelCoverage::Left;
}

// D2R's HD in-game side panels use a governed 2560x1440 layout space. The
// standard left panel ends at x=81+1250 and the standard right panel begins at
// screenWidth-1342. Scale by the limiting display dimension, exactly as the HD
// UI profile does. A small inward margin prevents antialiased MapSense pixels
// from touching panel artwork. Proven full coverage returns false so callers
// emit no MapSense map pixels for that frame; unknown states do not alter the
// clip.
[[nodiscard]] constexpr auto TryResolveNativeUiMapHorizontalClip(
        std::int32_t nativeWidth,
        std::int32_t nativeHeight,
        std::uint32_t activeMask,
        NativeUiMapHorizontalClip& output) noexcept -> bool {
    if (nativeWidth <= 0 || nativeWidth > 32768
        || nativeHeight <= 0 || nativeHeight > 32768) {
        return false;
    }

    const auto coverage = ClassifyNativeUiMapPanelCoverage(activeMask);
    if (coverage == NativeUiMapPanelCoverage::Full) return false;

    constexpr std::int64_t referenceWidth = 2560;
    constexpr std::int64_t referenceHeight = 1440;
    constexpr std::int64_t leftPanelFarEdge = 1331;
    constexpr std::int64_t rightPanelNearEdgeOffset = 1342;
    constexpr std::int32_t safetyMargin = 8;
    const auto widthLimited = static_cast<std::int64_t>(nativeWidth)
        * referenceHeight
        <= static_cast<std::int64_t>(nativeHeight) * referenceWidth;
    const auto scaleNumerator = widthLimited
        ? static_cast<std::int64_t>(nativeWidth)
        : static_cast<std::int64_t>(nativeHeight);
    const auto scaleDenominator = widthLimited
        ? referenceWidth
        : referenceHeight;
    const auto ceilingScaled = [scaleNumerator, scaleDenominator](
            std::int64_t value) constexpr noexcept -> std::int32_t {
        return static_cast<std::int32_t>(
            (value * scaleNumerator + scaleDenominator - 1)
            / scaleDenominator);
    };

    auto left = 0;
    auto right = nativeWidth;
    if (coverage == NativeUiMapPanelCoverage::Left) {
        left = ceilingScaled(leftPanelFarEdge) + safetyMargin;
    } else if (coverage == NativeUiMapPanelCoverage::Right) {
        right = nativeWidth
            - ceilingScaled(rightPanelNearEdgeOffset)
            - safetyMargin;
    }
    if (right <= left) return false;
    output = {
        .left = left,
        .right = right,
        .coverage = coverage,
    };
    return true;
}

struct NativeUiStateStatus final {
    bool active{};
    bool retainAutomapProjection{};
    std::uint32_t activeMask{};
    std::uint32_t blockingPanelMask{};
    // PanelService StockPanel bits that MapSense does not clip for.
    std::uint64_t otherStockPanels{};
    std::uint64_t readFailures{};
};

// Queries PanelService. Without getUiState, MapSense draws no map pixels.
[[nodiscard]] auto InitializeNativeUiState(
    const D2RL::PluginContext* context) noexcept -> bool;
void ShutdownNativeUiState() noexcept;
// Copies D2RLoader's last published UI state. Any thread. A failure is
// fail-closed for MapSense map pixels only.
[[nodiscard]] auto AcquireNativeUiStateStatus(
    NativeUiStateStatus& status) noexcept -> bool;

} // namespace RuffnecKk::MapSense
