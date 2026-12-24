#pragma once

// Life loss as the popups show it, from the combat events of D2RLoader 1.4.2
// (PluginSDK v0.6.0). A hit comes from the hit and hit result listeners, a
// poison, burn or other periodic loss from the life tick listener, a Crushing
// Blow from its own listener. Everything here is plain arithmetic on event
// values, so the tests need no game.

#include "floating_damage.hpp"

#include <D2RLPlugin/api.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace FloatingDamage::HpLoss {

inline constexpr std::uint32_t PoisonStateId = 2;
inline constexpr std::uint32_t BurningStateId = 115;
inline constexpr std::uint32_t OpenWoundsStateId = 62;

struct Loss {
    std::int32_t beforeFixed{};
    std::int32_t afterFixed{};
    std::int32_t popup{};
};

// The life that the player sees is the whole part of the 8.8 value.
constexpr std::int32_t VisibleHitpoints(std::int32_t fixedHitpoints) noexcept {
    return fixedHitpoints > 0 ? fixedHitpoints >> 8 : 0;
}

constexpr std::int32_t VisibleHitpointLoss(
    std::int32_t beforeFixed,
    std::int32_t afterFixed) noexcept {
    const std::int32_t before = VisibleHitpoints(beforeFixed);
    const std::int32_t after = VisibleHitpoints(afterFixed);
    return before > after ? before - after : 0;
}

// The loss of one hit or tick that removes removedFixed from beforeFixed. The
// game never leaves a unit below zero, so overkill does not show.
constexpr Loss LossFromRemoval(
    std::int32_t beforeFixed,
    std::int32_t removedFixed) noexcept {
    const std::int64_t after = static_cast<std::int64_t>(beforeFixed)
        - (removedFixed > 0 ? removedFixed : 0);
    const std::int32_t afterFixed =
        after > 0 ? static_cast<std::int32_t>(after) : 0;
    return Loss{
        beforeFixed,
        afterFixed,
        VisibleHitpointLoss(beforeFixed, afterFixed),
    };
}

// A hit that a listener cancelled wrote no life. The loss is the hit's own
// total: lifeAfter can also hold damage of another hit that started inside
// this hit's reaction, and that hit reports itself.
constexpr Loss LossFromHitResult(
    const D2RL::Combat::HitResultEvent& event) noexcept {
    if ((event.result & D2RL::Combat::HitResultCancelled) != 0)
        return Loss{event.lifeBefore, event.lifeBefore, 0};
    return LossFromRemoval(event.lifeBefore, event.total);
}

constexpr Loss LossFromLifeTick(
    const D2RL::Combat::LifeTickEvent& event) noexcept {
    if (event.action != D2RL::Combat::LifeTickAction::Native)
        return Loss{event.life, event.life, 0};
    return LossFromRemoval(event.life, event.amount);
}

// The game removes this life before the hit that carried the blow writes its
// own, so the hit's lifeBefore does not hold it and the two never overlap.
constexpr Loss LossFromCrushingBlow(
    const D2RL::Combat::CrushingBlowEvent& event) noexcept {
    return LossFromRemoval(event.life, event.damage);
}

// The largest damage type of the hit; the first one listed wins a tie.
constexpr Element ElementFromHit(const std::int32_t (&damage)[6]) noexcept {
    struct Component {
        D2RL::Combat::DamageType type;
        Element element;
    };
    constexpr std::array components{
        Component{D2RL::Combat::DamageType::Physical, Element::Physical},
        Component{D2RL::Combat::DamageType::Fire, Element::Fire},
        Component{D2RL::Combat::DamageType::Lightning, Element::Lightning},
        Component{D2RL::Combat::DamageType::Magic, Element::Magic},
        Component{D2RL::Combat::DamageType::Cold, Element::Cold},
        Component{D2RL::Combat::DamageType::Poison, Element::Poison},
    };
    std::int32_t largest{};
    Element result = Element::Physical;
    for (const auto& component : components) {
        const auto value = damage[static_cast<std::size_t>(component.type)];
        if (value > largest) {
            largest = value;
            result = component.element;
        }
    }
    return result;
}

// stateId is the state that removes the most life in the tick.
constexpr Element ElementFromTickState(std::uint32_t stateId) noexcept {
    if (stateId == BurningStateId) return Element::Fire;
    if (stateId == PoisonStateId) return Element::Poison;
    if (stateId == OpenWoundsStateId) return Element::Bleed;
    return Element::Physical;
}

constexpr Kind KindFromHitFlags(std::uint32_t flags) noexcept {
    return (flags & D2RL::Combat::HitCritical) != 0
        ? Kind::Critical
        : Kind::Normal;
}

struct PendingHit {
    std::uint64_t hitId{D2RL::Combat::NoHitId};
    std::uint32_t targetId{};
    Element element{Element::Physical};
};

// Monster hits between their hit event, which has the damage types, and their
// result event, which has the life. A hit can start inside another one, so
// there are several places. When all are taken the oldest hit gives way.
class PendingHits {
public:
    constexpr void Remember(const PendingHit& hit) noexcept {
        if (hit.hitId == D2RL::Combat::NoHitId) return;
        hits_[next_] = hit;
        next_ = (next_ + 1) % hits_.size();
    }

    constexpr bool Take(std::uint64_t hitId, PendingHit& hit) noexcept {
        if (hitId == D2RL::Combat::NoHitId) return false;
        for (auto& candidate : hits_) {
            if (candidate.hitId != hitId) continue;
            hit = candidate;
            candidate = {};
            return true;
        }
        return false;
    }

private:
    std::array<PendingHit, 32> hits_{};
    std::size_t next_{};
};

// The plugin works without this one: only the Crushing Blow numbers are missing.
inline bool HasCrushingBlowListener(
    const D2RL::CombatService* combat) noexcept {
    return combat != nullptr
        && combat->registerCrushingBlowListener != nullptr;
}

// Why the loader cannot supply the damage events, or null when it can.
inline const char* MissingService(
    const D2RL::CombatService* combat,
    const D2RL::UnitService* units) noexcept {
    if (!D2RL::HasCombatServiceField(
            combat, D2RL::CombatServiceRegisterHitResultListenerFieldEnd)
            || combat->registerHitListener == nullptr
            || combat->registerHitResultListener == nullptr
            || combat->unregisterListener == nullptr)
        return "the loader has no hit result listener";
    if (!D2RL::HasCombatServiceField(
            combat, D2RL::CombatServiceRegisterLifeTickListenerFieldEnd)
            || combat->registerLifeTickListener == nullptr)
        return "the loader has no life tick listener";
    if (!D2RL::HasUnitServiceField(
            units, D2RL::UnitServiceGetUnitInfoFieldEnd)
            || units->getUnitInfo == nullptr)
        return "the loader has no unit info service";
    return nullptr;
}

} // namespace FloatingDamage::HpLoss
