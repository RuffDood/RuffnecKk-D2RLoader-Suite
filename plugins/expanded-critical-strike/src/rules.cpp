#include "rules.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <limits>
#include <new>

namespace ecs {

namespace {

namespace combat = D2RL::Combat;

constexpr size_t Physical = static_cast<size_t>(combat::DamageType::Physical);
constexpr size_t MaxPending = 64;  // far above the players of a game; handles of ended games go when it is reached

void __cdecl DamageBuildCallback(const D2RL::PluginContext*, combat::DamageBuildEvent* event, void* self) noexcept {
	if (event != nullptr && event->structSize >= combat::DamageBuildEventAilmentsFieldEnd) {
		static_cast<Rules*>(self)->OnDamageBuild(*event);
	}
}

void __cdecl DamageCallback(const D2RL::PluginContext*, combat::DamageEvent* event, void* self) noexcept {
	if (event != nullptr && event->structSize >= combat::DamageEventHitIdFieldEnd) {
		static_cast<Rules*>(self)->OnDamage(*event);
	}
}

void __cdecl HitCallback(const D2RL::PluginContext*, combat::HitEvent* event, void* self) noexcept {
	if (event != nullptr && event->structSize >= combat::HitEventSize) {
		static_cast<Rules*>(self)->OnHit(*event);
	}
}

}  // namespace

auto CostWithoutCritical(int32_t cost, int64_t criticalPhysical, int64_t targetLife) noexcept -> int32_t {
	const int64_t basis = std::min(criticalPhysical, targetLife);
	if (cost <= 0 || basis <= 0) {
		return cost;
	}
	return static_cast<int32_t>(cost * std::min(criticalPhysical / 2, targetLife) / basis);
}

auto Rules::Install(const D2RL::PluginContext* context, const Settings& settings, const D2RL::CombatService* combatService,
                    const D2RL::StatService* stats, const D2RL::UnitService* units,
                    const MasteryServices& mastery) noexcept -> const char* {
	context_ = context;
	settings_ = settings;
	combat_ = combatService;
	stats_ = stats;
	units_ = units;
	mastery_ = mastery;
	if (!settings.impale && !settings.sacrifice && !settings.smite) {
		return nullptr;
	}
	if (!D2RL::HasCombatServiceField(combat_, D2RL::CombatServiceRegisterHitListenerFieldEnd)) {
		return "D2RLoader has no damage build or hit listener";
	}
	if (!D2RL::HasStatServiceField(stats_, D2RL::StatServiceReadVitalsFieldEnd)) {
		return "D2RLoader has no stat service";
	}
	if (!D2RL::HasUnitServiceField(units_, D2RL::UnitServiceRollUnitRandomFieldEnd)) {
		return "D2RLoader has no unit service";
	}
	hasMastery_ = HasMasteryServices(mastery_);
	if (!hasMastery_) {
		context_->LogWarn("Expanded Critical Strike: weapon masteries do not count, D2RLoader has no stat list, weapon, item or table service.");
	}
	const bool lowerCost = settings.sacrifice && !settings.criticalAffectsSelfDamage;
	combat::ListenerHandle damageHandle = combat::InvalidHandle, hitHandle = combat::InvalidHandle, buildHandle = combat::InvalidHandle;
	if (lowerCost) {
		// The lowest priorities: they see what the other plugins left
		const combat::DamageListener damage {.structSize = combat::DamageListenerSize,
		                                     .priority = std::numeric_limits<int32_t>::min(),
		                                     .callback = DamageCallback,
		                                     .userData = this};
		const combat::HitListener hit {.structSize = combat::HitListenerSize,
		                               .priority = std::numeric_limits<int32_t>::min(),
		                               .callback = HitCallback,
		                               .userData = this};
		if (combat_->registerDamageListener(context_, &damage, &damageHandle) != combat::Result::Success) {
			return "the damage listener was refused";
		}
		if (combat_->registerHitListener(context_, &hit, &hitHandle) != combat::Result::Success) {
			Unregister(damageHandle);
			return "the hit listener was refused";
		}
	}
	// The highest priority: the game's own critical rolls also come before what other plugins add to a hit
	const combat::DamageBuildListener build {.structSize = combat::DamageBuildListenerSize,
	                                         .priority = std::numeric_limits<int32_t>::max(),
	                                         .callback = DamageBuildCallback,
	                                         .userData = this};
	if (combat_->registerDamageBuildListener(context_, &build, &buildHandle) != combat::Result::Success) {
		Unregister(hitHandle);
		Unregister(damageHandle);
		return "the damage build listener was refused";
	}
	return nullptr;
}

void Rules::Unregister(combat::ListenerHandle handle) const noexcept {
	if (handle != combat::InvalidHandle) {
		(void)combat_->unregisterListener(context_, handle);
	}
}

auto Rules::Enabled(uint32_t skill) const noexcept -> bool {
	switch (skill) {
		case SkillImpale: return settings_.impale;
		case SkillSacrifice: return settings_.sacrifice;
		case SkillSmite: return settings_.smite;
		default: return false;
	}
}

auto Rules::IsPlayer(D2RL::UnitHandle unit) const noexcept -> bool {
	D2RL::Units::UnitInfo info {};
	info.structSize = D2RL::Units::UnitInfoSize;
	return units_->getUnitInfo(context_, unit, &info) == D2RL::Units::Result::Success &&
	       info.identity.type == D2RL::Lifecycle::UnitType::Player;
}

auto Rules::MasterySucceeds(D2RL::UnitHandle unit) noexcept -> bool {
	int32_t chance = 0;
	if (hasMastery_ && !ReadMasteryCritical(context_, mastery_, unit, &chance)) {
		WarnRefused();
	}
	return Roll(unit, chance, "weapon mastery");
}

auto Rules::StatSucceeds(D2RL::UnitHandle unit, uint32_t stat, const char* name) noexcept -> bool {
	int32_t chance = 0;
	if (stats_->readStat(context_, unit, stat, 0, D2RL::Stats::ValueKind::Effective, &chance) != D2RL::Stats::Result::Success) {
		WarnRefused();
		return false;
	}
	return Roll(unit, chance, name);
}

// As the game rolls: a number from 0 to 99 under the chance, on the unit's own random sequence, and none at chance 0
auto Rules::Roll(D2RL::UnitHandle unit, int32_t chance, const char* name) noexcept -> bool {
	if (chance <= 0) {
		return false;
	}
	uint32_t roll = 0;
	if (units_->rollUnitRandom(context_, unit, 100, &roll) != D2RL::Units::Result::Success) {
		WarnRefused();
		return false;
	}
	const bool success = static_cast<int32_t>(roll) < chance;
	Trace("  %s: chance %d, roll %u: %s", name, chance, roll, success ? "success" : "no");
	return success;
}

void Rules::WarnRefused() noexcept {
	if (!warned_) {
		warned_ = true;
		context_->LogWarn("Expanded Critical Strike: a critical chance or roll was refused and does not count. Logged once.");
	}
}

void Rules::OnDamageBuild(combat::DamageBuildEvent& event) noexcept {
	const combat::HitIdentity& hit = event.hit;
	if ((hit.flags & combat::HitMelee) != 0 && (hit.flags & combat::HitPlugin) == 0) {
		pending_.erase(hit.attacker);  // a new swing: the cost of a Sacrifice that never landed must not wait for another self-hit
	}
	if (!Enabled(hit.skillId)) {
		return;
	}
	Trace("build: hit %llu cast %llu, skill %u, flags 0x%x, attacker %llx, target %llx, physical %d",
	      static_cast<unsigned long long>(hit.hitId), static_cast<unsigned long long>(hit.castId), hit.skillId, hit.flags,
	      static_cast<unsigned long long>(hit.attacker), static_cast<unsigned long long>(hit.target), event.damage[Physical]);
	// Only the swing itself: not Sacrifice's hit on its own user, not an area or missile effect that names the skill, and
	// not a hit that is critical already
	if (hit.attacker == hit.target || (hit.flags & combat::HitMelee) == 0 ||
	    (hit.flags & (combat::HitMissile | combat::HitCritical | combat::HitPlugin)) != 0 || !IsPlayer(hit.attacker)) {
		return;
	}
	const bool lowerCost = hit.skillId == SkillSacrifice && !settings_.criticalAffectsSelfDamage;
	if (event.damage[Physical] <= 0 || (!MasterySucceeds(hit.attacker) &&
	                                    !StatSucceeds(hit.attacker, StatPassiveCriticalStrike, "critical strike") &&
	                                    !StatSucceeds(hit.attacker, StatDeadlyStrike, "deadly strike"))) {
		return;
	}
	const int64_t doubled = int64_t {event.damage[Physical]} * 2;
	event.damage[Physical] = static_cast<int32_t>(std::min<int64_t>(doubled, std::numeric_limits<int32_t>::max()));
	Trace("  physical is now %d", event.damage[Physical]);
	if (lowerCost) {
		if (pending_.size() >= MaxPending) {
			pending_.clear();
		}
		try {
			pending_[hit.attacker] = {hit.hitId, hit.target, 0};
		} catch (const std::bad_alloc&) {
			// This one hit keeps the full life cost
		}
	}
}

void Rules::OnDamage(const combat::DamageEvent& event) noexcept {
	if (event.type != combat::DamageType::Physical || event.hitId == combat::NoHitId) {
		return;
	}
	for (auto& [attacker, cost] : pending_) {
		if (cost.hitId == event.hitId) {
			cost.physical = std::max(event.damage, 0);
			Trace("  sacrifice: physical after resistance %d", cost.physical);
			return;
		}
	}
}

// Sacrifice's hit on its own user is its life cost. The game applies it before the hit on the target, so
// the target still has the life that capped the cost. In game this hit carries skill 0, not Sacrifice's.
void Rules::OnHit(combat::HitEvent& event) noexcept {
	const combat::HitIdentity& hit = event.hit;
	if (hit.attacker != hit.target || (hit.flags & combat::HitPlugin) != 0 || (hit.skillId != SkillSacrifice && hit.skillId != 0)) {
		return;
	}
	const auto found = pending_.find(hit.attacker);
	Trace("self-hit: hit %llu, skill %u, flags 0x%x, total %d, %s", static_cast<unsigned long long>(hit.hitId), hit.skillId, hit.flags,
	      event.total, found == pending_.end() ? "no critical cost waits" : "after a critical");
	if (found == pending_.end()) {
		return;
	}
	const PendingCost cost = found->second;
	pending_.erase(found);
	D2RL::Stats::StatVitals vitals {};
	vitals.structSize = D2RL::Stats::StatVitalsSize;
	const bool known = stats_->readVitals(context_, cost.target, &vitals) == D2RL::Stats::Result::Success && vitals.life > 0;
	const int32_t before = event.total;
	event.total = CostWithoutCritical(before, cost.physical, known ? vitals.life : std::numeric_limits<int64_t>::max());
	Trace("cost: physical %d, target life %d: %d -> %d", cost.physical, known ? vitals.life : -1, before, event.total);
}

void Rules::Trace(const char* format, ...) const noexcept {
	if (!trace_.load(std::memory_order_relaxed)) {
		return;
	}
	char text[400];
	const int head = std::snprintf(text, sizeof(text), "ecs-trace: ");
	va_list args;
	va_start(args, format);
	std::vsnprintf(text + head, sizeof(text) - head, format, args);
	va_end(args);
	context_->LogInfo(text);
}

}  // namespace ecs
