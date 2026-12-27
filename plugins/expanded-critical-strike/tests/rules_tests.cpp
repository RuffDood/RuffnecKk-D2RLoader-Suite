// Drives the registered listeners through fake D2RLoader services.
#include "../src/rules.hpp"

#include <cstdio>
#include <deque>
#include <fstream>
#include <iterator>
#include <limits>

namespace {

namespace combat = D2RL::Combat;
int g_failures = 0;
std::string g_shippedConfig;

#define CHECK(...) \
	do { \
		if (!(__VA_ARGS__)) { \
			++g_failures; \
			std::printf("FAILED line %d: %s\n", __LINE__, #__VA_ARGS__); \
		} \
	} while (false)

constexpr D2RL::UnitHandle Player = 1, Monster = 2, OtherPlayer = 3;
constexpr uint32_t Melee = combat::HitMelee;

// Skills.txt *Id and ItemStatCost.txt *ID, vanilla 3.4 and pd2rX. Row 21 is Ice Arrow.
static_assert(ecs::SkillImpale == 19 && ecs::SkillSacrifice == 96 && ecs::SkillSmite == 97);
static_assert(ecs::StatDeadlyStrike == 141 && ecs::StatPassiveCriticalStrike == 337);

struct Fake {
	int32_t critical = 0, deadly = 0, targetLife = 1'000'000;
	std::deque<uint32_t> rolls;
	int rollCount = 0, removed = 0;
	bool refuseBuild = false, refuseHit = false, refuseRoll = false, refuseStat = false, refuseVitals = false, refuseInfo = false;
	combat::DamageBuildListener build {};
	combat::DamageListener damage {};
	combat::HitListener hit {};
} g;

struct Services {
	D2RL::CombatService combat {};
	D2RL::StatService stats {};
	D2RL::UnitService units {};
	Services() {
		combat.serviceVersion = D2RL::CombatService::AbiVersion;
		combat.serviceSize = sizeof(combat);
		stats.serviceVersion = D2RL::StatService::AbiVersion;
		stats.serviceSize = sizeof(stats);
		units.serviceVersion = D2RL::UnitService::AbiVersion;
		units.serviceSize = sizeof(units);
		combat.registerDamageBuildListener = [](const D2RL::PluginContext*, const combat::DamageBuildListener* l, combat::ListenerHandle* h) noexcept {
			if (g.refuseBuild) return combat::Result::Unavailable;
			CHECK(l->structSize == combat::DamageBuildListenerSize && l->flags == 0 && l->reserved == 0);
			g.build = *l;
			*h = 1;
			return combat::Result::Success;
		};
		combat.registerDamageListener = [](const D2RL::PluginContext*, const combat::DamageListener* l, combat::ListenerHandle* h) noexcept {
			CHECK(l->structSize == combat::DamageListenerSize && l->flags == 0 && l->reserved == 0);
			g.damage = *l;
			*h = 2;
			return combat::Result::Success;
		};
		combat.registerHitListener = [](const D2RL::PluginContext*, const combat::HitListener* l, combat::ListenerHandle* h) noexcept {
			if (g.refuseHit) return combat::Result::Unavailable;
			CHECK(l->structSize == combat::HitListenerSize && l->flags == 0 && l->reserved == 0);
			g.hit = *l;
			*h = 3;
			return combat::Result::Success;
		};
		combat.unregisterListener = [](const D2RL::PluginContext*, combat::ListenerHandle) noexcept {
			++g.removed;
			return combat::Result::Success;
		};
		stats.readStat = [](const D2RL::PluginContext*, D2RL::UnitHandle unit, uint32_t stat, uint32_t layer, D2RL::Stats::ValueKind kind, int32_t* value) noexcept {
			CHECK(unit != Monster && layer == 0 && kind == D2RL::Stats::ValueKind::Effective);
			if (g.refuseStat) return D2RL::Stats::Result::NotFound;
			*value = stat == ecs::StatPassiveCriticalStrike ? g.critical : stat == ecs::StatDeadlyStrike ? g.deadly : 0;
			return D2RL::Stats::Result::Success;
		};
		stats.readVitals = [](const D2RL::PluginContext*, D2RL::UnitHandle unit, D2RL::Stats::StatVitals* vitals) noexcept {
			CHECK(vitals->structSize == D2RL::Stats::StatVitalsSize && unit == Monster);
			if (g.refuseVitals) return D2RL::Stats::Result::NotFound;
			vitals->life = unit == Monster ? g.targetLife : 0;
			return D2RL::Stats::Result::Success;
		};
		units.getUnitInfo = [](const D2RL::PluginContext*, D2RL::UnitHandle unit, D2RL::Units::UnitInfo* info) noexcept {
			CHECK(info->structSize == D2RL::Units::UnitInfoSize);
			if (g.refuseInfo) return D2RL::Units::Result::NotFound;
			info->identity.type = unit == Monster ? D2RL::Lifecycle::UnitType::Monster : D2RL::Lifecycle::UnitType::Player;
			return D2RL::Units::Result::Success;
		};
		units.rollUnitRandom = [](const D2RL::PluginContext*, D2RL::UnitHandle unit, uint32_t range, uint32_t* value) noexcept {
			CHECK(range == 100 && unit != Monster);
			++g.rollCount;
			if (g.refuseRoll) return D2RL::Units::Result::Unavailable;
			*value = g.rolls.empty() ? 99 : g.rolls.front();
			if (!g.rolls.empty()) g.rolls.pop_front();
			return D2RL::Units::Result::Success;
		};
	}
};

struct Game {
	Services services;
	D2RL::PluginContext context {};
	ecs::Rules rules;
	const char* why;
	explicit Game(const ecs::Settings& settings = {}, const Fake& fake = {}) {
		g = fake;
		why = rules.Install(&context, settings, &services.combat, &services.stats, &services.units);
	}
	// The physical and fire damage after the build listener
	struct Built {
		int32_t physical, fire;
	};
	auto Build(uint32_t skill, int32_t physical, uint64_t hitId = 10, uint32_t flags = Melee, D2RL::UnitHandle attacker = Player,
	           D2RL::UnitHandle target = Monster) -> Built {
		combat::DamageBuildEvent event {};
		event.structSize = combat::DamageBuildEventSize;
		event.hit = {.hitId = hitId, .attacker = attacker, .source = attacker, .target = target, .skillId = skill, .flags = flags};
		event.nativeDamage[0] = event.damage[0] = physical;
		event.nativeDamage[1] = event.damage[1] = 77;
		g.build.callback(&context, &event, g.build.userData);
		return {event.damage[0], event.damage[1]};
	}
	void Resisted(int32_t physical, uint64_t hitId = 10) {
		combat::DamageEvent event {};
		event.structSize = combat::DamageEventSize;
		event.type = combat::DamageType::Physical;
		event.damage = physical;
		event.hitId = hitId;
		g.damage.callback(&context, &event, g.damage.userData);
	}
	auto Hit(int32_t total, D2RL::UnitHandle attacker = Player, D2RL::UnitHandle target = Player, uint32_t skill = ecs::SkillSacrifice,
	         uint32_t flags = 0) -> int32_t {
		combat::HitEvent event {};
		event.structSize = combat::HitEventSize;
		event.hit = {.hitId = 11, .attacker = attacker, .source = attacker, .target = target, .skillId = skill, .flags = flags};
		event.total = total;
		g.hit.callback(&context, &event, g.hit.userData);
		return event.total;
	}
};

auto Throws(const char* text) -> bool {
	try {
		(void)ecs::ParseSettings(text);
		return false;
	} catch (const std::exception&) {
		return true;
	}
}

void SettingsTests() {
	const auto defaults = ecs::ParseSettings(g_shippedConfig);
	CHECK(defaults.impale && defaults.sacrifice && defaults.smite && defaults.criticalAffectsSelfDamage);
	const auto empty = ecs::ParseSettings("");
	CHECK(empty.impale && empty.sacrifice && empty.smite && empty.criticalAffectsSelfDamage);
	const auto some = ecs::ParseSettings("[skills]\nsmite = false\n[sacrifice]\ncritical_affects_self_damage = false\n[d2rl]\nx = 1\n");
	CHECK(some.impale && some.sacrifice && !some.smite && !some.criticalAffectsSelfDamage);
	const auto noImpale = ecs::ParseSettings("[skills]\nimpale = false\n");
	CHECK(!noImpale.impale && noImpale.sacrifice && noImpale.smite && noImpale.criticalAffectsSelfDamage);
	const auto noSacrifice = ecs::ParseSettings("[skills]\nsacrifice = false\n");
	CHECK(noSacrifice.impale && !noSacrifice.sacrifice && noSacrifice.smite && noSacrifice.criticalAffectsSelfDamage);
	CHECK(Throws("[skills]\nsmit = true\n"));
	CHECK(Throws("[skills]\nsmite = 1\n"));
	CHECK(Throws("[other]\n"));
	CHECK(Throws("skills = true\n"));
	CHECK(Throws("[skills\n"));
}

void CriticalTests() {
	for (const uint32_t skill : {ecs::SkillImpale, ecs::SkillSacrifice, ecs::SkillSmite}) {
		Game game({}, {.critical = 50, .rolls = {49}});
		CHECK(game.why == nullptr);
		const auto built = game.Build(skill, 1000);
		CHECK(built.physical == 2000 && built.fire == 77);
	}
	{  // a roll equal to the chance fails
		Game game({}, {.critical = 50, .rolls = {50}});
		CHECK(game.Build(ecs::SkillSmite, 1000).physical == 1000);
	}
	{  // deadly strike is rolled after critical strike fails, and one success doubles once
		Game game({}, {.critical = 50, .deadly = 50, .rolls = {99, 0}});
		CHECK(game.Build(ecs::SkillSmite, 1000).physical == 2000 && g.rollCount == 2);
		Game both({}, {.critical = 50, .deadly = 50, .rolls = {0, 0}});
		CHECK(both.Build(ecs::SkillSmite, 1000).physical == 2000 && g.rollCount == 1);
	}
	{  // no chance, no roll
		Game game;
		CHECK(game.Build(ecs::SkillSmite, 1000).physical == 1000 && g.rollCount == 0);
	}
	{  // hits that never roll
		Game game({}, {.critical = 100, .rolls = {0}});
		CHECK(game.Build(0, 1000).physical == 1000);
		CHECK(game.Build(21, 1000).physical == 1000);  // Ice Arrow
		CHECK(game.Build(ecs::SkillSacrifice, 1000, 10, 0).physical == 1000);
		CHECK(game.Build(ecs::SkillSacrifice, 1000, 10, combat::HitMissile).physical == 1000);
		CHECK(game.Build(ecs::SkillSmite, 1000, 10, Melee | combat::HitCritical).physical == 1000);
		CHECK(game.Build(ecs::SkillSmite, 1000, 10, Melee | combat::HitPlugin).physical == 1000);
		CHECK(game.Build(ecs::SkillSmite, 1000, 10, Melee, Monster, Player).physical == 1000);
		CHECK(game.Build(ecs::SkillSacrifice, 1000, 10, Melee, Player, Player).physical == 1000);
		CHECK(game.Build(ecs::SkillSmite, 0).physical == 0);
		CHECK(g.rollCount == 0);
	}
	// each switch, as written in the settings file, turns off its own skill only
	constexpr struct {
		const char* text;
		uint32_t off;
	} Switches[] {{"[skills]\nimpale = false\n", ecs::SkillImpale},
	              {"[skills]\nsacrifice = false\n", ecs::SkillSacrifice},
	              {"[skills]\nsmite = false\n", ecs::SkillSmite}};
	for (const auto& [text, off] : Switches) {
		Game game(ecs::ParseSettings(text), {.critical = 100, .rolls = {0, 0}});
		for (const uint32_t skill : {ecs::SkillImpale, ecs::SkillSacrifice, ecs::SkillSmite}) {
			CHECK(game.Build(skill, 1000).physical == (skill == off ? 1000 : 2000));
		}
		CHECK(g.rollCount == 2);
	}
	{  // no overflow, and a refused roll keeps the hit normal
		Game game({}, {.critical = 100, .rolls = {0}});
		CHECK(game.Build(ecs::SkillSmite, 2'000'000'000).physical == std::numeric_limits<int32_t>::max());
		Game refused({}, {.critical = 100, .refuseRoll = true});
		CHECK(refused.Build(ecs::SkillSmite, 1000).physical == 1000);
		Game noStat({}, {.critical = 100, .rolls = {0}, .refuseStat = true});
		CHECK(noStat.Build(ecs::SkillSmite, 1000).physical == 1000);
		Game noInfo({}, {.critical = 100, .rolls = {0}, .refuseInfo = true});
		CHECK(noInfo.Build(ecs::SkillSmite, 1000).physical == 1000);
	}
}

void CostTests() {
	constexpr ecs::Settings Lower {.criticalAffectsSelfDamage = false};
	{  // with the default, the cost is not touched and its listeners are not registered
		Game game({}, {.critical = 100, .rolls = {0}});
		CHECK(g.build.callback != nullptr && g.damage.callback == nullptr && g.hit.callback == nullptr);
	}
	{  // the cost loses the critical share, once
		Game game(Lower, {.critical = 100, .rolls = {0}});
		(void)game.Build(ecs::SkillSacrifice, 1000);
		game.Resisted(1900);
		CHECK(game.Hit(500, Player, Monster) == 500);  // the hit on the target
		CHECK(game.Hit(152) == 76);
		CHECK(game.Hit(152) == 152);
	}
	{  // a normal hit keeps its cost, also after a critical swing that never landed
		Game game(Lower, {.critical = 50, .rolls = {0, 99}});
		(void)game.Build(ecs::SkillSacrifice, 1000, 10);
		game.Resisted(2000, 10);
		(void)game.Build(ecs::SkillSacrifice, 1000, 12);
		game.Resisted(1000, 12);
		CHECK(game.Hit(80) == 80);
	}
	{  // any later swing drops the cost of a critical that never landed; an explosion or a plugin's hit does not
		Game game(Lower, {.critical = 100, .rolls = {0, 0}});
		(void)game.Build(ecs::SkillSacrifice, 1000);
		game.Resisted(2000);
		(void)game.Build(0, 500, 12);
		CHECK(game.Hit(80, Player, Player, 0) == 80);
		(void)game.Build(ecs::SkillSacrifice, 1000);
		game.Resisted(2000);
		(void)game.Build(0, 500, 12, 0);
		(void)game.Build(0, 500, 13, Melee | combat::HitPlugin);
		CHECK(game.Hit(80, Player, Player, 0) == 40);
	}
	{  // Smite and Impale have no cost to change
		Game game(Lower, {.critical = 100, .rolls = {0}});
		(void)game.Build(ecs::SkillSmite, 1000);
		game.Resisted(2000);
		CHECK(game.Hit(80) == 80);
	}
	{  // the target's life caps both bases; a plugin's hit does not take the cost; skill 0 is accepted
		Game game(Lower, {.critical = 100, .targetLife = 1500, .rolls = {0}});
		(void)game.Build(ecs::SkillSacrifice, 1000);
		game.Resisted(2000);
		CHECK(game.Hit(120, Player, Player, 0, combat::HitPlugin) == 120);
		CHECK(game.Hit(120, Player, Player, ecs::SkillSmite) == 120);
		CHECK(game.Hit(120, Player, Player, 0) == 80);
		Game unknown(Lower, {.critical = 100, .targetLife = 1500, .rolls = {0}, .refuseVitals = true});
		(void)unknown.Build(ecs::SkillSacrifice, 1000);
		unknown.Resisted(2000);
		CHECK(unknown.Hit(120) == 60);  // the target is gone: half
	}
	{  // two players keep their own costs
		Game game(Lower, {.critical = 100, .rolls = {0, 0}});
		(void)game.Build(ecs::SkillSacrifice, 1000, 20, Melee, Player);
		(void)game.Build(ecs::SkillSacrifice, 1000, 21, Melee, OtherPlayer);
		game.Resisted(2000, 20);
		game.Resisted(2000, 21);
		CHECK(game.Hit(100, OtherPlayer, OtherPlayer) == 50);
		CHECK(game.Hit(100) == 50);
	}
	// The game caps the basis at the target's life: 8 % of min(damage, life)
	CHECK(ecs::CostWithoutCritical(160, 2000, 100'000) == 80);
	CHECK(ecs::CostWithoutCritical(80, 2000, 1000) == 80);    // both bases are the target's life
	CHECK(ecs::CostWithoutCritical(120, 2000, 1500) == 80);   // 1500 -> 1000
	CHECK(ecs::CostWithoutCritical(0, 2000, 1500) == 0);
	CHECK(ecs::CostWithoutCritical(80, 0, 1500) == 80);
	CHECK(ecs::CostWithoutCritical(2'000'000'000, 2'147'483'647, 2'147'483'647) == 999'999'999);
}

void InstallTests() {
	Game off({.impale = false, .sacrifice = false, .smite = false});
	CHECK(off.why == nullptr && g.build.callback == nullptr);
	Game noSacrifice({.sacrifice = false, .criticalAffectsSelfDamage = false});
	CHECK(noSacrifice.why == nullptr && g.build.callback != nullptr && g.hit.callback == nullptr);
	{  // the roll comes before what other plugins add; the cost is lowered after them
		Game game({.criticalAffectsSelfDamage = false});
		CHECK(g.build.priority == std::numeric_limits<int32_t>::max());
		CHECK(g.damage.priority == std::numeric_limits<int32_t>::min() && g.hit.priority == std::numeric_limits<int32_t>::min());
	}
	Game build({.criticalAffectsSelfDamage = false}, {.refuseBuild = true});
	CHECK(build.why != nullptr && g.removed == 2);
	Game hit({.criticalAffectsSelfDamage = false}, {.refuseHit = true});
	CHECK(hit.why != nullptr && g.removed == 1 && g.build.callback == nullptr);
	Services old;
	old.combat.serviceSize = D2RL::CombatServiceRegisterDamageBuildListenerFieldEnd;
	D2RL::PluginContext context {};
	ecs::Rules rules;
	CHECK(rules.Install(&context, {}, &old.combat, &old.stats, &old.units) != nullptr);
	CHECK(rules.Install(&context, {}, nullptr, nullptr, nullptr) != nullptr);
}

}  // namespace

int main(int argc, char** argv) {
	std::ifstream file(argc > 1 ? argv[1] : "", std::ios::binary);
	g_shippedConfig.assign(std::istreambuf_iterator<char>(file), {});
	CHECK(!g_shippedConfig.empty());
	SettingsTests();
	CriticalTests();
	CostTests();
	InstallTests();
	std::printf("%s\n", g_failures == 0 ? "all checks passed" : "checks failed");
	return g_failures == 0 ? 0 : 1;
}
