#include "target_points.hpp"

#include <cmath>
#include <iostream>

namespace {

namespace Overlay = D2RL::Overlay;
using FloatingDamage::TargetPoints;
using Source = TargetPoints::Source;

struct Monster {
    bool top{true};
    bool origin{true};
    bool visible{true};
    float x{100.0f};
    float feet{400.0f};
    float height{80.0f};

    Overlay::Result operator()(
            Overlay::UnitAnchor anchor,
            Overlay::Point* point,
            bool* onScreen) const {
        const bool isTop = anchor == Overlay::UnitAnchor::Top;
        if (isTop ? !top : !origin) return Overlay::Result::Unavailable;
        *point = {x, isTop ? feet - height : feet};
        *onScreen = visible;
        return Overlay::Result::Success;
    }
};

bool Expect(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool At(const Overlay::Point& point, float x, float y) {
    return std::fabs(point.x - x) < 0.01f && std::fabs(point.y - y) < 0.01f;
}

} // namespace

int main() {
    bool ok = true;
    TargetPoints targets;
    Overlay::Point point{};
    Monster monster{};

    targets.BeginFrame(0.0, 720.0f);
    ok &= Expect(targets.Place(7, monster, point) == Source::Top
            && At(point, 100.0f, 320.0f),
        "A living monster has its numbers at the top.");

    // It dies and its corpse slides: only the feet are left.
    monster.top = false;
    monster.x = 130.0f;
    targets.BeginFrame(0.1, 720.0f);
    ok &= Expect(targets.Place(7, monster, point) == Source::Origin
            && At(point, 130.0f, 320.0f),
        "Numbers stay at the same height above the corpse.");
    targets.BeginFrame(5.0, 720.0f);
    ok &= Expect(targets.Place(8, monster, point) == Source::Origin
            && At(point, 130.0f, 400.0f - 86.4f),
        "A corpse that was never seen alive gets the default height.");

    // The body leaves the game: the last point is held for a moment.
    monster.origin = false;
    targets.BeginFrame(5.2, 720.0f);
    ok &= Expect(targets.Place(8, monster, point) == Source::Held
            && At(point, 130.0f, 400.0f - 86.4f),
        "Numbers keep the last point at first.");
    targets.BeginFrame(5.3, 720.0f);
    ok &= Expect(targets.Place(8, monster, point) == Source::None,
        "Holding a point must not extend itself.");

    // Walking off the screen hides at once and forgets the point.
    monster = {};
    targets.BeginFrame(6.0, 720.0f);
    (void)targets.Place(9, monster, point);
    monster.visible = false;
    ok &= Expect(targets.Place(9, monster, point) == Source::None,
        "Off the screen there is no number.");
    monster.top = monster.origin = false;
    ok &= Expect(targets.Place(9, monster, point) == Source::None,
        "Off the screen there is no last point.");
    // The window grows to twice its size while a corpse still has numbers.
    monster = {};
    targets.BeginFrame(8.0, 720.0f);
    (void)targets.Place(10, monster, point);
    monster.top = false;
    monster.feet = 800.0f;
    targets.BeginFrame(8.1, 1440.0f);
    ok &= Expect(targets.Place(10, monster, point) == Source::Origin
            && At(point, 100.0f, 640.0f),
        "The height above a corpse follows the window size.");
    return ok ? 0 : 1;
}
