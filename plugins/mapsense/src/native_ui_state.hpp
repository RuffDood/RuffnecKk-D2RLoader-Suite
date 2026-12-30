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
    // Open panels are cut out of the map drawing later. They must not make all
    // MapSense content disappear from the free region.
    return gameplayReady;
}

inline constexpr std::uint32_t NativeUiStashPanelState = 24U;

[[nodiscard]] constexpr auto StockPanelBit(
        D2RL::Panels::StockPanel panel) noexcept -> std::uint64_t {
    return std::uint64_t{1U} << static_cast<std::uint32_t>(panel);
}

// Stock panels with their own bit in MapSense's mask.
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

// A panel that hides part of the map is open: every stock panel except the
// automap itself and the pause menu, which closes the automap.
[[nodiscard]] constexpr auto IsMapHidingPanelOpen(
        std::uint64_t openStockPanels) noexcept -> bool {
    return (openStockPanels
        & ~(StockPanelBit(D2RL::Panels::StockPanel::Automap)
            | StockPanelBit(D2RL::Panels::StockPanel::PauseMenu))) != 0U;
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

// While the Quest Log is open, D2R's local-player automap pass stops
// refreshing. The last value-only projection may be kept then, but only while
// the automap is still open and neither Player Inventory nor the Skill Tree is.
[[nodiscard]] constexpr auto ShouldRetainNativeAutomapProjectionForQuest(
        std::uint32_t activeMask) noexcept -> bool {
    return (activeMask & NativeUiAutomapStateMask) != 0U
        && (activeMask & (std::uint32_t{1U} << NativeUiQuestPanelState)) != 0U
        && (activeMask & ((std::uint32_t{1U} << 1U)
            | (std::uint32_t{1U} << 4U))) == 0U;
}

struct NativeUiStateStatus final {
    bool active{};
    bool retainAutomapProjection{};
    std::uint32_t activeMask{};
    bool mapHidingPanelOpen{};
    // Open StockPanel bits without their own bit in activeMask, for the log.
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
