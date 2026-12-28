// Weapon mastery critical, Critical Strike and Deadly Strike for Impale, Sacrifice and Smite, on D2RLoader's PluginSDK
// 0.6.0 services only.
//
// The game prepares the damage of these three skills itself and skips its critical rolls for them. The damage build
// listener makes the rolls and doubles the prepared physical damage before resistance. No game address is used.
#pragma once
#include "mastery.hpp"
#include "settings.hpp"

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/combat.h>
#include <D2RLPlugin/stats.h>
#include <D2RLPlugin/units.h>

#include <atomic>
#include <cstdint>
#include <unordered_map>

namespace ecs {

inline constexpr uint32_t SkillImpale = 19, SkillSacrifice = 96, SkillSmite = 97;    // Skills.txt *Id
inline constexpr uint32_t StatDeadlyStrike = 141, StatPassiveCriticalStrike = 337;  // ItemStatCost.txt rows

// The life cost of a Sacrifice without the critical bonus. The game takes the cost from the smaller of the physical
// damage and the target's life, so the cost shrinks by the same share as that basis. All amounts are 8.8 fixed point.
[[nodiscard]] auto CostWithoutCritical(int32_t cost, int64_t criticalPhysical, int64_t targetLife) noexcept -> int32_t;

class Rules {
public:
	// Null when every needed listener is registered, else the reason. Registers nothing when all three skills are off.
	[[nodiscard]] auto Install(const D2RL::PluginContext* context, const Settings& settings, const D2RL::CombatService* combat,
	                           const D2RL::StatService* stats, const D2RL::UnitService* units,
	                           const MasteryServices& mastery) noexcept -> const char*;
	void SetTrace(bool on) noexcept { trace_.store(on, std::memory_order_relaxed); }

	void OnDamageBuild(D2RL::Combat::DamageBuildEvent& event) noexcept;
	void OnDamage(const D2RL::Combat::DamageEvent& event) noexcept;
	void OnHit(D2RL::Combat::HitEvent& event) noexcept;

private:
	// A critical Sacrifice whose life cost is still to come
	struct PendingCost {
		uint64_t hitId;
		D2RL::UnitHandle target;
		int32_t physical;  // after resistance: the amount the game takes the cost from
	};

	[[nodiscard]] auto Enabled(uint32_t skill) const noexcept -> bool;
	[[nodiscard]] auto IsPlayer(D2RL::UnitHandle unit) const noexcept -> bool;
	[[nodiscard]] auto MasterySucceeds(D2RL::UnitHandle unit) noexcept -> bool;
	[[nodiscard]] auto StatSucceeds(D2RL::UnitHandle unit, uint32_t stat, const char* name) noexcept -> bool;
	[[nodiscard]] auto Roll(D2RL::UnitHandle unit, int32_t chance, const char* name) noexcept -> bool;
	void WarnRefused() noexcept;
	void Unregister(D2RL::Combat::ListenerHandle handle) const noexcept;
	void Trace(const char* format, ...) const noexcept;

	const D2RL::PluginContext* context_ = nullptr;
	const D2RL::CombatService* combat_ = nullptr;
	const D2RL::StatService* stats_ = nullptr;
	const D2RL::UnitService* units_ = nullptr;
	MasteryServices mastery_;
	bool hasMastery_ = false;
	Settings settings_;
	std::atomic<bool> trace_ {false};
	bool warned_ = false;
	std::unordered_map<D2RL::UnitHandle, PendingCost> pending_;  // by attacker; game thread only
};

}  // namespace ecs
