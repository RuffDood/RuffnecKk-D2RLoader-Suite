#pragma once

#include <D2RLPlugin/overlay.h>

#include <cstdint>
#include <unordered_map>

namespace FloatingDamage {

// Where the numbers of each monster go on the screen. A corpse can lose the
// point above it, and a monster can leave the game while its numbers are
// still up. Then the numbers stay above the body, or stay in place for a
// moment. Used on the UI thread only.
class TargetPoints {
public:
    enum class Source { None, Top, Origin, Held };

    // Numbers keep the last point this long after the monster is gone.
    static constexpr double HoldSeconds = 0.25;
    // For a monster whose height was never seen: a zombie's, as a share of
    // the screen height.
    static constexpr float DefaultHeight = 0.12f;

    void BeginFrame(double now, float screenHeight) noexcept {
        now_ = now;
        screenHeight_ = screenHeight;
        std::erase_if(targets_, [now](const auto& target) {
            return now - target.second.seen > HoldSeconds;
        });
    }

    // project(anchor, &point, &visible) returns an Overlay::Result.
    template <typename Project>
    Source Place(
            std::uint32_t unitId,
            const Project& project,
            D2RL::Overlay::Point& point) {
        using D2RL::Overlay::Result;
        using D2RL::Overlay::UnitAnchor;
        bool visible{};
        const auto known = targets_.find(unitId);
        // A share of the screen height, so it stays right after a resize.
        float height = known != targets_.end()
            ? known->second.height : DefaultHeight;
        D2RL::Overlay::Point top{};
        if (project(UnitAnchor::Top, &top, &visible) == Result::Success) {
            if (!visible) return Forget(unitId);
            // The height is read once, while the monster is tracked.
            D2RL::Overlay::Point feet{};
            if (known == targets_.end() && screenHeight_ > 0.0f
                    && project(UnitAnchor::Origin, &feet, &visible)
                        == Result::Success)
                height = (feet.y - top.y) / screenHeight_;
            targets_[unitId] = {top, height, now_};
            point = top;
            return Source::Top;
        }
        D2RL::Overlay::Point origin{};
        if (project(UnitAnchor::Origin, &origin, &visible)
                == Result::Success) {
            if (!visible) return Forget(unitId);
            point = {origin.x, origin.y - height * screenHeight_};
            targets_[unitId] = {point, height, now_};
            return Source::Origin;
        }
        if (known == targets_.end()) return Source::None;
        point = known->second.point;
        return Source::Held;
    }

    // The monster's height on the screen, for one that Place just found.
    float Height(std::uint32_t unitId) const noexcept {
        const auto known = targets_.find(unitId);
        return screenHeight_
            * (known != targets_.end() ? known->second.height : DefaultHeight);
    }

private:
    struct Target {
        D2RL::Overlay::Point point;
        float height;
        double seen;
    };

    // Off the screen: no number, also not at the last point.
    Source Forget(std::uint32_t unitId) noexcept {
        targets_.erase(unitId);
        return Source::None;
    }

    std::unordered_map<std::uint32_t, Target> targets_;
    double now_{};
    float screenHeight_{};
};

} // namespace FloatingDamage
