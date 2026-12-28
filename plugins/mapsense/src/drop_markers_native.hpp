#pragma once

// Drop Markers (#1170): client-only observation of ground items and the chat
// line for a ticked rune. The policy and data live in drop_markers.hpp.
//
// Detection reads the client's own unit hash table on D2RLoader's UI thread. It
// installs no hook, calls no drop routine and sends no packet, so another
// player's client and the host never see it; MapSense stays optional for them.

#include "automap_projection.hpp"
#include "drop_markers.hpp"
#include "mapsense_config.hpp"

#include <D2RLPlugin/api.h>

#include <filesystem>
#include <memory>
#include <span>
#include <vector>

struct ImFont;

namespace RuffnecKk::MapSense {

// Verifies the native surfaces and the chat path, then creates the pump timer.
// A failed fingerprint leaves the feature off with one logged reason.
auto InitializeDropMarkers(
    const D2RL::PluginContext* context,
    const D2RL::ThreadService* threads) noexcept -> bool;
void ShutdownDropMarkers() noexcept;

// Reads the runes from the game's loaded tables and the other items from the
// TXT files: the active mod's, or the vanilla one for a table that the mod
// leaves alone or without a mod. Then publishes the list.
// Returns the number of rows.
auto LoadDropMarkersRows(
    std::span<const std::filesystem::path> modDirectories,
    std::span<const std::filesystem::path> vanillaDirectories) noexcept
    -> std::size_t;

// The rune list the tab shows; empty until the tables were read.
[[nodiscard]] auto DropMarkersRows() noexcept
    -> std::shared_ptr<const std::vector<DropRuneRow>>;

// Whether the Pillar column works now (#1172): the add-overlay routines are
// verified and the game draws HD graphics. Safe from the render thread.
[[nodiscard]] auto DropMarkersPillarAvailability() noexcept
    -> DropPillarAvailability;

// Publishes the Chat line, Pop-up and Pillar ticks to the UI-thread scan.
void PublishDropMarkersTicks(const DropsOptions& drops) noexcept;

// A new game starts: the record of seen items is cleared.
void BeginDropMarkersGame() noexcept;
// The local player is in a game (true) or the game was left (false).
void SetDropMarkersActive(bool active) noexcept;

// One ticked item on the ground, on the automap in native coordinates.
struct DropAutomapMarker final {
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t nativeWidth{};
    std::int32_t nativeHeight{};
    DropRowKind kind{};
};

// Projects the ticked ground items of the last scan. UI thread, once per automap pass.
void ProjectDropMarkers(const AutomapFrame& frame) noexcept;
// Whether a scan found a ticked item, so the automap pass has something to project.
[[nodiscard]] auto HasDropMarkersOnGround() noexcept -> bool;
// The markers of the last automap pass; empty once that pass is too old. Render thread.
void AcquireDropAutomapMarkers(std::vector<DropAutomapMarker>& markers) noexcept;
[[nodiscard]] auto WantsDropAutomapMarkersFrame() noexcept -> bool;

// True while a pop-up line is pending or fading; the renderer then submits a
// frame even with the menu closed.
[[nodiscard]] auto HasDropMarkersPopups() noexcept -> bool;
// Draws the pop-up lines (#1171) on the foreground draw list: rune-coloured
// text with a drop shadow, centred, stacking down from ~18% of the height.
// Also shows chat lines whose chat path is unavailable. `selectFont` gives the
// font that can draw a line: the map labels' Exocet, or the localized fallback.
void DrawDropMarkersPopups(
    float displayWidth,
    float displayHeight,
    ImFont* (*selectFont)(const char* text) noexcept) noexcept;

} // namespace RuffnecKk::MapSense
