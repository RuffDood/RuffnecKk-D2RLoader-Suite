#include "dropdown_hit_test.hpp"

#include <cstdio>

namespace {

unsigned Checks{};
unsigned Failures{};

void Check(bool condition, const char* description) {
    ++Checks;
    if (!condition) {
        ++Failures;
        std::printf("FAIL: %s\n", description);
    }
}

// What a click gives: -2 for a miss, otherwise the option row (0 is "Off").
long long Option(const MapSeedSelector::DropdownHitGeometry& geometry,
        float x, float y) {
    std::size_t option{};
    return MapSeedSelector::DropdownOptionAtPoint(geometry, x, y, option)
        ? static_cast<long long>(option) : -2;
}

} // namespace

int main() {
    using MapSeedSelector::DropdownHitGeometry;

    // Measured in game: 1920x1080 client area whose origin is at desktop
    // 638,30; the control is at client 428,0, 224x28; "Off" and two seeds.
    // Rows are 28 * 43 / 56 = 21.5 high: 28..49.5, 49.5..71, 71..92.5.
    const DropdownHitGeometry below{
        .controlX = 428.0F, .controlY = 0.0F,
        .controlWidth = 224.0F, .controlHeight = 28.0F,
        .rowHeightUnits = 43, .controlHeightUnits = 56,
        .optionCount = 3, .expandedAbove = false,
    };
    Check(Option(below, 583.0F, 34.0F) == 0, "the first row is Off");
    Check(Option(below, 578.0F, 67.0F) == 1, "the second row is the first seed");
    Check(Option(below, 575.0F, 91.0F) == 2, "the third row is the second seed");
    Check(Option(below, 1019.0F, 256.0F) == -2, "a point away from the list misses");
    // The same clicks as desktop points (client point + 638,30) must miss:
    // comparing them with the client rectangle was the fault.
    Check(Option(below, 1213.0F, 121.0F) == -2, "a desktop point is not a client point");
    Check(Option(below, 1216.0F, 97.0F) == -2, "a second desktop point misses too");

    Check(Option(below, 500.0F, 27.9F) == -2, "the control itself is not a row");
    Check(Option(below, 500.0F, 28.0F) == 0, "the list starts at the control's bottom edge");
    Check(Option(below, 500.0F, 49.4F) == 0, "just above the first row's end");
    Check(Option(below, 500.0F, 49.5F) == 1, "a row's end belongs to the next row");
    Check(Option(below, 500.0F, 92.4F) == 2, "just inside the last row");
    Check(Option(below, 500.0F, 92.5F) == -2, "the list's bottom edge is outside");
    Check(Option(below, 427.9F, 60.0F) == -2, "left of the control misses");
    Check(Option(below, 428.0F, 60.0F) == 1, "the left edge is inside");
    Check(Option(below, 651.9F, 60.0F) == 1, "just inside the right edge");
    Check(Option(below, 652.0F, 60.0F) == -2, "the right edge is outside");

    // Expanded above the control, rows run upwards from it: the row next to
    // the control is the last option.
    DropdownHitGeometry above = below;
    above.controlY = 500.0F;
    above.expandedAbove = true;  // list 435.5..500
    Check(Option(above, 500.0F, 499.0F) == 0, "above: the row next to the control is Off");
    Check(Option(above, 500.0F, 470.0F) == 1, "above: the middle row");
    Check(Option(above, 500.0F, 436.0F) == 2, "above: the top row is the last seed");
    Check(Option(above, 500.0F, 435.4F) == -2, "above: over the list misses");
    Check(Option(above, 500.0F, 500.0F) == -2, "above: the control is not a row");

    // A scaled client area (2560x1440: everything times 4/3).
    const DropdownHitGeometry scaled{
        .controlX = 570.667F, .controlY = 0.0F,
        .controlWidth = 298.667F, .controlHeight = 37.333F,
        .rowHeightUnits = 43, .controlHeightUnits = 56,
        .optionCount = 3, .expandedAbove = false,
    };
    Check(Option(scaled, 700.0F, 45.0F) == 0, "scaled: first row");
    Check(Option(scaled, 700.0F, 80.0F) == 1, "scaled: second row");
    Check(Option(scaled, 700.0F, 120.0F) == 2, "scaled: third row");

    DropdownHitGeometry broken = below;
    broken.optionCount = 0;
    Check(Option(broken, 500.0F, 40.0F) == -2, "no options: miss");
    broken = below;
    broken.controlHeight = 0.0F;
    Check(Option(broken, 500.0F, 40.0F) == -2, "an empty control rectangle: miss");
    broken = below;
    broken.controlHeightUnits = 0;
    Check(Option(broken, 500.0F, 40.0F) == -2, "a zero layout height: miss");
    broken = below;
    broken.rowHeightUnits = 0;
    Check(Option(broken, 500.0F, 40.0F) == -2, "a zero row height: miss");

    std::printf("%u checks, %u failures\n", Checks, Failures);
    return Failures == 0 ? 0 : 1;
}
