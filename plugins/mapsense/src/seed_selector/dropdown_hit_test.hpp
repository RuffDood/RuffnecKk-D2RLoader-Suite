#pragma once

#include <cstddef>

// The arithmetic of the seed dropdown's row hit test, kept free of Win32 and of
// the selector's state so it can be tested. The point and the control
// rectangle must be in the same coordinate space.
namespace MapSeedSelector {

struct DropdownHitGeometry {
    float controlX{};
    float controlY{};
    float controlWidth{};
    float controlHeight{};
    // Layout heights of one option row and of the control; only their ratio
    // matters (the control rectangle is already scaled).
    int rowHeightUnits{};
    int controlHeightUnits{};
    std::size_t optionCount{};  // "Off" plus the saved seeds
    bool expandedAbove{};
};

// True when the point lies on a row of the expanded list. optionIndex is then
// the row in list order: 0 is "Off", 1.. are the saved seeds.
[[nodiscard]] constexpr bool DropdownOptionAtPoint(
        const DropdownHitGeometry& geometry, float pointX, float pointY,
        std::size_t& optionIndex) noexcept {
    optionIndex = 0;
    if (geometry.optionCount == 0 || geometry.controlWidth <= 0.0F
            || geometry.controlHeight <= 0.0F
            || geometry.controlHeightUnits <= 0) {
        return false;
    }
    const float rowHeight = geometry.controlHeight
        * static_cast<float>(geometry.rowHeightUnits)
        / static_cast<float>(geometry.controlHeightUnits);
    if (rowHeight <= 0.0F) return false;
    const float listTop = geometry.expandedAbove
        ? geometry.controlY
            - rowHeight * static_cast<float>(geometry.optionCount)
        : geometry.controlY + geometry.controlHeight;
    const float rowOffset = pointY - listTop;
    if (pointX < geometry.controlX
            || pointX >= geometry.controlX + geometry.controlWidth
            || rowOffset < 0.0F
            || rowOffset >= rowHeight
                * static_cast<float>(geometry.optionCount)) {
        return false;
    }
    const auto visualRow = static_cast<std::size_t>(rowOffset / rowHeight);
    if (visualRow >= geometry.optionCount) return false;
    optionIndex = geometry.expandedAbove
        ? geometry.optionCount - 1 - visualRow : visualRow;
    return true;
}

}  // namespace MapSeedSelector
