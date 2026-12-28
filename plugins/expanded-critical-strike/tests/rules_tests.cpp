// Drives the registered listeners through fake D2RLoader services.
#include "../src/rules.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iterator>
#include <limits>
#include <new>
#include <vector>

namespace {
bool g_outOfMemory = false;
}

auto operator new(size_t size) -> void* {
	void* const memory = g_outOfMemory ? nullptr : std::malloc(size);
	if (memory == nullptr) {
		throw std::bad_alloc();
	}
	return memory;
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, size_t) noexcept { std::free(memory); }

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
static_assert(ecs::StatMasteryMeleeCritical == 344);

// Items, and the ItemTypes rows a mastery's layer names. Any row number works: the plugin reads the code from the table.
constexpr D2RL::UnitHandle Sword = 100, Axe = 101, Shield = 102, Bow = 103;
constexpr uint32_t TypeAxe = 28, TypeSword = 30, TypeWeapon = 45;
constexpr uint32_t OneWeapon = 1U << 14, TwoWeapons = 2U << 14;

struct Fake {
	int32_t critical = 0, deadly = 0, targetLife = 1'000'000;
	std::deque<uint32_t> rolls;
	int rollCount = 0, removed = 0;
	bool refuseBuild = false, refuseHit = false, refuseRoll = false, refuseStat = false, refuseVitals = false, refuseInfo = false;
	std::vector<D2RL::Stats::StatEntry> masteries;
	D2RL::UnitHandle right = 0, left = 0;
	uint32_t activeSet = 0;
	bool refuseList = false, refuseWeapons = false, refuseTable = false, refuseItem = false, refuseType = false, refuseBank = false,
	     refuseColumn = false, refuseRead = false;
	uint32_t refusedRow = UINT32_MAX;                // an ItemTypes row that cannot be read
	const char* column = "code";                    // the name the table knows the type code by
	uint32_t rightFlags = 0, leftFlags = 0;         // item flags
	combat::DamageBuildListener build {};
	combat::DamageListener damage {};
	combat::HitListener hit {};
} g;

struct Services {
	D2RL::CombatService combat {};
	D2RL::StatService stats {};
	D2RL::UnitService units {};
	D2RL::InventoryService inventory {};
	D2RL::ItemService items {};
	D2RL::DataTableService tables {};
	Services() {
		AddMasteryServices();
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
	auto Mastery() const -> ecs::MasteryServices { return {&stats, &inventory, &items, &tables}; }
	void AddMasteryServices() {
		inventory.serviceVersion = D2RL::InventoryService::AbiVersion;
		inventory.serviceSize = sizeof(inventory);
		items.serviceVersion = D2RL::ItemService::AbiVersion;
		items.serviceSize = sizeof(items);
		tables.serviceVersion = D2RL::DataTableService::AbiVersion;
		tables.serviceSize = sizeof(tables);
		stats.forEachStat = [](const D2RL::PluginContext* context, D2RL::UnitHandle unit, D2RL::Stats::ValueKind kind,
		                       D2RL::Stats::StatCallback callback, void* user, uint32_t*) noexcept {
			CHECK(unit != Monster && kind == D2RL::Stats::ValueKind::Effective);
			if (g.refuseList) return D2RL::Stats::Result::Unavailable;
			for (const auto& entry : g.masteries) {
				if (callback(context, &entry, user) == D2RL::Units::Visit::Stop) break;
			}
			return D2RL::Stats::Result::Success;
		};
		inventory.getWeaponState = [](const D2RL::PluginContext*, D2RL::UnitHandle, D2RL::Inventory::WeaponState* state) noexcept {
			CHECK(state->structSize == D2RL::Inventory::WeaponStateSize && state->flags == 0);
			if (g.refuseWeapons) return D2RL::Inventory::Result::Unavailable;
			state->activeSet = g.activeSet;
			(g.activeSet == 0 ? state->primaryRight : state->secondaryRight) = g.right;
			(g.activeSet == 0 ? state->primaryLeft : state->secondaryLeft) = g.left;
			return D2RL::Inventory::Result::Success;
		};
		items.getItemInfoForUnit = [](const D2RL::PluginContext*, D2RL::UnitHandle item, D2RL::Items::ItemInfo* info) noexcept {
			CHECK(info->structSize == D2RL::Items::ItemInfoSize && item != D2RL::InvalidUnitHandle);
			if (g.refuseItem) return D2RL::Items::Result::Unavailable;
			info->nativeFlags = D2RL::Items::ItemFlagIdentified | (item == g.right ? g.rightFlags : g.leftFlags);
			return D2RL::Items::Result::Success;
		};
		items.isItemOfType = [](const D2RL::PluginContext*, D2RL::UnitHandle item, D2RL::Inventory::ItemTypeFourCC type, bool* result) noexcept {
			if (g.refuseType) return D2RL::Items::Result::Unavailable;
			// Seen in game on D2RLoader 1.4.2: a short code matches with its trailing space only, not with a zero byte
			const auto is = [&](const char (&code)[5]) { return std::memcmp(type.value, code, 4) == 0; };
			*result = item == Sword ? is("weap") || is("mele") || is("swor")
			        : item == Axe   ? is("weap") || is("mele") || is("axe ")
			        : item == Bow   ? is("weap") || is("bow ")
			                        : is("shld");
			return D2RL::Items::Result::Success;
		};
		tables.getUnitBank = [](const D2RL::PluginContext*, D2RL::UnitHandle, D2RL::DataTables::Bank* bank) noexcept {
			if (g.refuseBank) return D2RL::DataTables::Result::Unavailable;
			*bank = D2RL::DataTables::Bank::Rotw;
			return D2RL::DataTables::Result::Success;
		};
		tables.getRow = [](const D2RL::PluginContext*, D2RL::DataTables::Bank bank, D2RL::DataTables::TableId table, uint32_t row,
		                   D2RL::DataTables::RowView* view) noexcept {
			CHECK(bank == D2RL::DataTables::Bank::Rotw && table == D2RL::DataTables::TableId::ItemTypes);
			CHECK(view->structSize == D2RL::DataTables::RowViewSize);
			if (g.refuseTable || row == g.refusedRow) return D2RL::DataTables::Result::NotFound;
			view->rowIndex = row;
			return D2RL::DataTables::Result::Success;
		};
		tables.getColumnInfo = [](const D2RL::PluginContext*, D2RL::DataTables::TableId table, const char* name, D2RL::DataTables::ColumnInfo* info) noexcept {
			CHECK(info->structSize == D2RL::DataTables::ColumnInfoSize && table == D2RL::DataTables::TableId::ItemTypes);
			if (g.refuseColumn || std::strcmp(name, g.column) != 0) return D2RL::DataTables::Result::NotFound;
			return D2RL::DataTables::Result::Success;
		};
		tables.readColumn = [](const D2RL::PluginContext*, const D2RL::DataTables::RowView* row, const D2RL::DataTables::ColumnInfo*,
		                       D2RL::DataTables::ColumnValue* value) noexcept {
			CHECK(value->structSize == D2RL::DataTables::ColumnValueSize && value->type == D2RL::DataTables::ColumnType::Code);
			if (g.refuseRead) return D2RL::DataTables::Result::Unavailable;
			// "axe" is padded with a space, as in the compiled table
			std::memcpy(&value->code, row->rowIndex == TypeAxe ? "axe " : row->rowIndex == TypeSword ? "swor" : "weap", 4);
			return D2RL::DataTables::Result::Success;
		};
	}
};

auto Mastery(uint32_t layer, int32_t chance) -> D2RL::Stats::StatEntry {
	return {.statId = ecs::StatMasteryMeleeCritical, .layer = layer, .value = chance};
}

struct Game {
	Services services;
	D2RL::PluginContext context {};
	ecs::Rules rules;
	const char* why;
	explicit Game(const ecs::Settings& settings = {}, const Fake& fake = {}) {
		g = fake;
		why = rules.Install(&context, settings, &services.combat, &services.stats, &services.units, services.Mastery());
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

void MasteryTests() {
	const auto chance = [](std::vector<D2RL::Stats::StatEntry> masteries, D2RL::UnitHandle right, D2RL::UnitHandle left, uint32_t set = 0) {
		Game game({}, {.masteries = std::move(masteries), .right = right, .left = left, .activeSet = set});
		int32_t value = -1;
		CHECK(ecs::ReadMasteryCritical(&game.context, game.services.Mastery(), Player, &value));
		return value;
	};
	CHECK(chance({}, Sword, 0) == 0);
	CHECK(chance({Mastery(TypeSword, 20)}, Sword, 0) == 20);
	CHECK(chance({Mastery(TypeSword, 20)}, Axe, 0) == 0);
	CHECK(chance({Mastery(TypeAxe, 20)}, Axe, 0) == 20);                                // a short code
	CHECK(chance({Mastery(TypeSword, 20)}, 0, 0) == 0);                                 // bare hands
	CHECK(chance({Mastery(TypeSword, 20)}, Shield, Sword) == 20);                       // the weapon in the left hand
	CHECK(chance({Mastery(TypeSword, 20)}, Sword, Shield, 1) == 20);                    // the second weapon set
	CHECK(chance({Mastery(TypeSword, 20), Mastery(TypeAxe, 30)}, Sword, Axe) == 20);    // two weapons: the right one
	CHECK(chance({Mastery(TypeSword, 20), Mastery(TypeWeapon, 15)}, Sword, 0) == 20);   // the highest, not the sum
	CHECK(chance({Mastery(TypeWeapon, 15), Mastery(TypeSword, 20)}, Sword, 0) == 20);
	CHECK(chance({Mastery(0, 12)}, Bow, 0) == 12);                                      // no type: any weapon
	CHECK(chance({Mastery(TypeWeapon | OneWeapon, 25)}, Sword, Shield) == 25);          // Levitate
	CHECK(chance({Mastery(TypeWeapon | OneWeapon, 25)}, Sword, Axe) == 0);
	CHECK(chance({Mastery(TypeWeapon | TwoWeapons, 25)}, Sword, Axe) == 25);
	CHECK(chance({Mastery(TypeWeapon | TwoWeapons, 25)}, Sword, 0) == 0);
	CHECK(chance({{.statId = 347, .layer = TypeSword, .value = 90}}, Sword, 0) == 0);   // the throwing mastery's chance
	// every mastery counts, however many there are: D2RLoader 1.4.2 has no limit, the game's own function stopped at 32
	for (const size_t others : {31, 32, 33, 63, 64, 65, 200}) {
		std::vector<D2RL::Stats::StatEntry> many(others, Mastery(TypeAxe, 90));
		many.push_back(Mastery(TypeSword, 30));
		CHECK(chance(many, Sword, 0) == 30);
		many.front() = Mastery(TypeSword, 40);
		CHECK(chance(many, Sword, 0) == 40);
	}
	{  // a broken weapon, or one that cannot be equipped, is no weapon: the other hand counts, and as one weapon
		const auto unusable = [](uint32_t rightFlags, uint32_t leftFlags, uint32_t layer, D2RL::UnitHandle left) {
			Game game({}, {.masteries = {Mastery(layer, 20)}, .right = Sword, .left = left, .rightFlags = rightFlags, .leftFlags = leftFlags});
			int32_t value = -1;
			CHECK(ecs::ReadMasteryCritical(&game.context, game.services.Mastery(), Player, &value));
			return value;
		};
		for (const uint32_t flag : {D2RL::Items::ItemFlagBroken, D2RL::Items::ItemFlagNoEquip}) {
			CHECK(unusable(flag, 0, TypeSword, Shield) == 0);
			CHECK(unusable(flag, 0, 0, Shield) == 0);
			CHECK(unusable(flag, 0, TypeAxe, Axe) == 20);
			CHECK(unusable(flag, 0, TypeSword, Axe) == 0);
			CHECK(unusable(0, flag, TypeSword, Axe) == 20);
			CHECK(unusable(flag, 0, OneWeapon, Axe) == 20 && unusable(0, flag, OneWeapon, Axe) == 20);
			CHECK(unusable(flag, 0, TwoWeapons, Axe) == 0 && unusable(0, flag, TwoWeapons, Axe) == 0);
			CHECK(unusable(flag, flag, 0, Axe) == 0);
			CHECK(unusable(0, flag, TypeSword, Shield) == 20);
		}
	}
	for (const char* column : {"Code", "code"}) {
		Game game({}, {.masteries = {Mastery(TypeSword, 20)}, .right = Sword, .column = column});
		int32_t value = -1;
		CHECK(ecs::ReadMasteryCritical(&game.context, game.services.Mastery(), Player, &value) && value == 20);
	}
	for (const bool first : {true, false}) {  // one mastery that cannot be read leaves the others
		Fake fake {.masteries = {Mastery(TypeSword, 20), Mastery(TypeAxe, 90)}, .right = Sword, .refusedRow = TypeAxe};
		if (first) std::swap(fake.masteries[0], fake.masteries[1]);
		Game game({}, fake);
		int32_t value = -1;
		CHECK(!ecs::ReadMasteryCritical(&game.context, game.services.Mastery(), Player, &value) && value == 20);
	}

	for (const uint32_t skill : {ecs::SkillImpale, ecs::SkillSacrifice, ecs::SkillSmite}) {
		Game game({}, {.rolls = {24}, .masteries = {Mastery(TypeSword, 25)}, .right = Sword, .left = Shield});
		CHECK(game.Build(skill, 1000).physical == 2000 && g.rollCount == 1);
	}
	{  // mastery, critical strike, deadly strike: the first success ends the rolls and doubles once
		const Fake all {.critical = 50, .deadly = 60, .masteries = {Mastery(TypeSword, 25)}, .right = Sword};
		constexpr struct {
			uint32_t rolls[3];
			int count, physical;
		} Cases[] {{{0, 0, 0}, 1, 2000}, {{25, 49, 0}, 2, 2000}, {{25, 50, 59}, 3, 2000}, {{25, 50, 60}, 3, 1000}};
		for (const auto& c : Cases) {
			Fake fake = all;
			fake.rolls.assign(std::begin(c.rolls), std::end(c.rolls));
			Game game({}, fake);
			CHECK(game.Build(ecs::SkillSacrifice, 1000).physical == c.physical && g.rollCount == c.count);
		}
	}
	// a refused mastery read leaves the other two rolls
	for (bool Fake::*refused : {&Fake::refuseList, &Fake::refuseWeapons, &Fake::refuseTable, &Fake::refuseItem, &Fake::refuseType,
	                            &Fake::refuseBank, &Fake::refuseColumn, &Fake::refuseRead}) {
		Fake fake {.critical = 100, .rolls = {0}, .masteries = {Mastery(TypeSword, 100)}, .right = Sword};
		fake.*refused = true;
		Game game({}, fake);
		int32_t value = -1;
		CHECK(!ecs::ReadMasteryCritical(&game.context, game.services.Mastery(), Player, &value) && value == 0);
		CHECK(game.Build(ecs::SkillSmite, 1000).physical == 2000 && g.rollCount == 1);
	}
	{  // a mastery critical lowers the life cost like the others
		Game game({.criticalAffectsSelfDamage = false}, {.rolls = {0}, .masteries = {Mastery(TypeSword, 100)}, .right = Sword});
		(void)game.Build(ecs::SkillSacrifice, 1000);
		game.Resisted(2000);
		CHECK(game.Hit(80) == 40);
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
	{  // at 64 waiting costs the old ones are dropped: they stay at the full cost, the new one is still lowered
		constexpr D2RL::UnitHandle First = 1000;
		Fake fake {.critical = 100};
		fake.rolls.assign(65, 0);
		Game game(Lower, fake);
		for (uint32_t i = 0; i < 65; ++i) {
			(void)game.Build(ecs::SkillSacrifice, 1000, 100 + i, Melee, First + i);
			game.Resisted(2000, 100 + i);
		}
		CHECK(game.Hit(80, First, First) == 80);
		CHECK(game.Hit(80, First + 64, First + 64) == 40);
	}
	{  // out of memory: the hit is still doubled and only keeps the full cost
		Game game(Lower, {.critical = 100, .rolls = {0, 0}});
		g_outOfMemory = true;
		const int32_t physical = game.Build(ecs::SkillSacrifice, 1000).physical;
		g_outOfMemory = false;
		CHECK(physical == 2000);
		CHECK(game.Hit(80) == 80);
		(void)game.Build(ecs::SkillSacrifice, 1000);
		game.Resisted(2000);
		CHECK(game.Hit(80) == 40);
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
	CHECK(rules.Install(&context, {}, &old.combat, &old.stats, &old.units, old.Mastery()) != nullptr);
	// Without a service the mastery needs, only the mastery is off
	for (int missing = 0; missing < 8; ++missing) {
		g = {.critical = 50, .rolls = {49}, .masteries = {Mastery(TypeSword, 100)}, .right = Sword};
		Services part;
		ecs::MasteryServices mastery = part.Mastery();
		switch (missing) {
			case 0: mastery.stats = nullptr; break;
			case 1: mastery.inventory = nullptr; break;
			case 2: mastery.items = nullptr; break;
			case 3: mastery.tables = nullptr; break;
			case 4: part.stats.serviceSize = D2RL::StatServiceForEachStatFieldEnd - 1; break;
			case 5: part.inventory.serviceSize = offsetof(D2RL::InventoryService, getWeaponState); break;
			case 6: part.items.serviceSize = offsetof(D2RL::ItemService, isItemOfType); break;
			case 7: part.tables.serviceSize = D2RL::DataTableServiceReadColumnFieldEnd - 1; break;
		}
		CHECK(!ecs::HasMasteryServices(mastery));
		ecs::Rules partRules;
		const char* const why = partRules.Install(&context, {}, &part.combat, &part.stats, &part.units, mastery);
		CHECK(why == nullptr && g.build.callback != nullptr);
		if (why == nullptr) {
			combat::DamageBuildEvent event {};
			event.structSize = combat::DamageBuildEventSize;
			event.hit = {.hitId = 10, .attacker = Player, .source = Player, .target = Monster, .skillId = ecs::SkillSmite, .flags = Melee};
			event.damage[0] = 1000;
			g.build.callback(&context, &event, g.build.userData);
			CHECK(event.damage[0] == 2000 && g.rollCount == 1);
		}
	}
	CHECK(rules.Install(&context, {}, nullptr, nullptr, nullptr, {}) != nullptr);
}

}  // namespace

int main(int argc, char** argv) {
	std::ifstream file(argc > 1 ? argv[1] : "", std::ios::binary);
	g_shippedConfig.assign(std::istreambuf_iterator<char>(file), {});
	CHECK(!g_shippedConfig.empty());
	SettingsTests();
	CriticalTests();
	MasteryTests();
	CostTests();
	InstallTests();
	std::printf("%s\n", g_failures == 0 ? "all checks passed" : "checks failed");
	return g_failures == 0 ? 0 : 1;
}
