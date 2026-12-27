#pragma once

// Automap positions from D2RLoader's OverlayService (#1486). The service projects a ground
// position in client pixels; MapSense keeps its own native automap coordinates, so its drawing,
// clips and scaling stay as they were.

#include <D2RLPlugin/context.h>
#include <D2RLPlugin/overlay.h>

#include <cmath>
#include <cstdint>

namespace RuffnecKk::MapSense {

// One automap pass: where the game picture sits in the client area, the native size it stands
// for, and the map's clip in native coordinates. The native size is the size of the picture in
// pixels: everything MapSense draws scales it back to the window, so only the ratio counts.
struct AutomapFrame final {
    D2RL::Overlay::Rect picture{};
    std::int32_t nativeWidth{};
    std::int32_t nativeHeight{};
    std::int32_t clipLeft{};
    std::int32_t clipTop{};
    std::int32_t clipWidth{};
    std::int32_t clipHeight{};
};

namespace Detail {

// Client coordinates are the isometric transform of subtiles: x = 16 (sx - sy), y = 8 (sx + sy).
[[nodiscard]] constexpr auto AutomapWorldFromClient(
        std::int32_t clientX,
        std::int32_t clientY) noexcept -> D2RL::Overlay::WorldPosition {
    const auto x = static_cast<std::int64_t>(clientX);
    const auto doubleY = std::int64_t{2} * clientY;
    return {
        static_cast<float>(static_cast<double>(x + doubleY) / 32.0),
        static_cast<float>(static_cast<double>(doubleY - x) / 32.0),
    };
}

// The native coordinate behind one client pixel. The service cuts the fraction off after it
// scales a native point, so the way back rounds away from zero; at scale 1 nothing changes.
[[nodiscard]] inline auto AutomapNativeFromPixel(
        float pixel,
        float pictureStart,
        float pictureEnd,
        std::int32_t nativeSize,
        std::int32_t& output) noexcept -> bool {
    const auto span = static_cast<double>(pictureEnd) - pictureStart;
    if (!std::isfinite(pixel) || !(span > 0.0) || nativeSize <= 0) return false;
    const auto native = (static_cast<double>(pixel) - pictureStart) * nativeSize / span;
    constexpr auto MaximumMagnitude = 1'000'000'000.0;
    if (!(std::abs(native) < MaximumMagnitude)) return false;
    constexpr auto Tolerance = 0.01;
    output = static_cast<std::int32_t>(
        pixel < 0.0F ? std::floor(native + Tolerance) : std::ceil(native - Tolerance));
    return true;
}

} // namespace Detail

// Finds the service at load. False when it lacks a call MapSense needs.
[[nodiscard]] auto BindAutomapProjection(const D2RL::PluginContext* context) noexcept -> bool;
// Reads the view and the map's clip for this pass. UI thread, inside a game. A failure keeps the
// native size when the view was read, and leaves the rest empty.
[[nodiscard]] auto ReadAutomapFrame(AutomapFrame& output) noexcept -> bool;
// Projects client coordinates onto the automap, in native coordinates. UI thread.
[[nodiscard]] auto ProjectClientToAutomap(
    const AutomapFrame& frame,
    std::int32_t clientX,
    std::int32_t clientY,
    std::int32_t& nativeX,
    std::int32_t& nativeY) noexcept -> bool;

} // namespace RuffnecKk::MapSense
