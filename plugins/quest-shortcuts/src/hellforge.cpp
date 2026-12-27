// Hell's Forge: once Hephasto is dead, one click breaks the Hellforge, with no soulstone and no hammer.
//
// The forge's operate lays the soulstone, then counts hammer strikes and breaks the forge on the third. A click that may break it
// puts the forge one strike from breaking and answers "yes" to the game's two item questions. The game does the rest: gems, rune,
// quest flags, quest log. The game also deletes a soulstone or hammer that the player does carry.
//
// While Hephasto lives, the forge takes no soulstone: the player keeps it. Laid early it would block the one-click break, because
// the client then sends no click for a player without the hammer. Cain says his line and hands over nothing.
//
// Hephasto's death and the start of a game come from SDK listeners. The death stays in this plugin's memory for one game: inside
// a native hook PluginDataService::getData does not find the host's Game value (seen in game on 2026-12-27).
// No SDK 0.6.0 service answers a question inside an object's operate or a quest's dialogue, so those three
// calls are redirected. The operate is wrapped in the same transaction, not through GameFunctionService, so all four apply or none.
#include "game.h"
#include "rules.h"

namespace qs {
namespace {

namespace hf = hellforge;

constexpr size_t ObjectMode = 0x0c;    // int32
constexpr size_t QuestOpen = 0x11;     // uint8: the quest takes part in this game
constexpr size_t QuestStrikes = 0x2c;  // int32

constexpr const char* QuestPattern = "48 8b 4d 67 8d 50 18 48 8b 09 e8 ?? ?? ?? ?? 48 8b f0 80 78 11 00 0f 84";
constexpr int OperateBeforeQuest = -0xb8;  // the operate's first byte
constexpr uint32_t QuestCallAt = 10;
constexpr const char* ItemPattern =
    "48 8b 4d 67 85 c0 41 b8 68 66 68 20 41 bc 6d 73 73 20 45 0f 44 c4 48 8b 51 10 48 8b 09 e8 ?? ?? ?? ?? 48 8b f8 48 85 c0 "
    "0f 84";
constexpr uint32_t ItemCallAt = 29;
constexpr uint64_t ItemAfterQuest = 0x5f;
constexpr const char* WeaponPattern = "48 8b c8 e8 ?? ?? ?? ?? 48 3b c7 74 07 33 ff e9 ?? ?? ?? ?? ff 46 2c 45 32 f6 83 7e 2c 02";
constexpr uint32_t WeaponCallAt = 3;
constexpr uint64_t WeaponAfterQuest = 0x1ad;
constexpr const char* CainPattern =
    "41 b8 6d 73 73 20 c7 44 24 28 00 00 00 00 c7 44 24 20 02 00 00 00 e8 ?? ?? ?? ?? 48 85 c0 0f 84";
constexpr uint32_t CainCallAt = 22;
// SetObjectMode from 15 bytes past its start.
constexpr const char* SetModePattern = "48 85 c9 74 05 83 39 05";
constexpr int SetModeOffset = -15;

struct Operate {
	void* game;
	void* object;
	void* player;
};

using OperateFn = int32_t (*)(Operate* operate) noexcept;
using QuestDataFn = std::byte* (*)(void* game, int32_t quest) noexcept;
using FindItemFn = void* (*)(void* game, void* player, uint32_t code) noexcept;
using WeaponFn = void* (*)(void* inventory) noexcept;
using SetModeFn = void (*)(void* object, int32_t mode) noexcept;
OperateFn g_operate = nullptr;
QuestDataFn g_questData = nullptr;
FindItemFn g_findItem = nullptr;
WeaponFn g_weapon = nullptr;
SetModeFn g_setMode = nullptr;

// The click under way, on the host's game thread.
bool g_breaks = false, g_refusesStone = false;

// The "yes" to both questions. The game reads its item row, 0 here, which is no quest item, then only compares the two answers.
alignas(16) std::byte g_item[0x200];

// Host's game thread only.
bool g_dead = false;

void __cdecl OnGame(const D2RL::PluginContext*, const D2RL::Lifecycle::HostGameEvent*, void*) noexcept { g_dead = false; }

void __cdecl OnDeath(const D2RL::PluginContext*, const D2RL::Lifecycle::MonsterDeathEvent* event, void*) noexcept {
	if (event->monster.classId != hf::Hephasto) {
		return;
	}
	g_dead = true;
	Info("hellforge: Hephasto is dead, one click breaks the forge");
}

auto OnOperate(Operate* operate) noexcept -> int32_t {
	std::byte* quest = operate == nullptr ? nullptr : g_questData(operate->game, hf::Quest);
	const QuestFlags flags = quest == nullptr ? QuestFlags {} : ReadFlags(operate->game, operate->player, hf::QuestRow);
	if (!flags.known) {
		return g_operate(operate);
	}
	const auto mode = At<int32_t>(operate->object, ObjectMode);
	if (!hf::BreaksOnClick(At<uint8_t>(quest, QuestOpen) != 0, flags.granted, flags.pending, g_dead, mode)) {
		g_refusesStone = hf::RefusesStone(g_dead, mode);
		const int32_t result = g_operate(operate);
		g_refusesStone = false;
		return result;
	}
	const auto strikes = At<int32_t>(quest, QuestStrikes);
	g_setMode(operate->object, hf::ModeStone);
	Put(quest, QuestStrikes, hf::StrikesBeforeLast);
	g_breaks = true;
	const int32_t result = g_operate(operate);
	g_breaks = false;
	if (At<int32_t>(operate->object, ObjectMode) == hf::ModeBroken) {
		Info("hellforge: broken on click");
	} else {  // the game refused: the forge goes back to what it was
		g_setMode(operate->object, hf::ModeEmpty);
		Put(quest, QuestStrikes, strikes);
		Warn("hellforge: the game refused the click");
	}
	return result;
}

auto FindForgeItem(void* game, void* player, uint32_t code) noexcept -> void* {
	return g_refusesStone ? nullptr : g_breaks ? g_item : g_findItem(game, player, code);
}

auto WeaponInHand(void* inventory) noexcept -> void* { return g_breaks ? g_item : g_weapon(inventory); }

// Cain only tests the answer against null.
auto CainSoulstone(void*, void* player, uint32_t, int32_t, int32_t, int32_t) noexcept -> void* { return player; }

}  // namespace

auto InstallHellforge() noexcept -> const char* {
	if (!D2RL::HasLifecycleServiceField(g_game.lifecycle, D2RL::LifecycleServiceUnregisterListenerFieldEnd)) {
		return "D2RLoader has no game start or monster death service";
	}
	Hooks hooks;
	const uint64_t quest = hooks.Find(QuestPattern), operate = hooks.Find(QuestPattern, OperateBeforeQuest);
	const uint64_t item = hooks.Find(ItemPattern), weapon = hooks.Find(WeaponPattern), cain = hooks.Find(CainPattern);
	const uint64_t setMode = hooks.Find(SetModePattern, SetModeOffset);
	if (quest == 0 || operate == 0 || cain == 0 || setMode == 0 || item != quest + ItemAfterQuest || weapon != quest + WeaponAfterQuest) {
		return "this game version is not supported";
	}
	g_questData = reinterpret_cast<QuestDataFn>(Hooks::CallTarget(quest + QuestCallAt));
	g_findItem = reinterpret_cast<FindItemFn>(Hooks::CallTarget(item + ItemCallAt));
	g_weapon = reinterpret_cast<WeaponFn>(Hooks::CallTarget(weapon + WeaponCallAt));
	g_setMode = reinterpret_cast<SetModeFn>(g_game.context->exeBase + setMode);
	// The listeners first: without them the forge would refuse stones and never break.
	const D2RL::Lifecycle::MonsterDeathListener listener {.structSize = D2RL::Lifecycle::MonsterDeathListenerSize, .callback = OnDeath};
	const D2RL::Lifecycle::HostGameListener games {.structSize = D2RL::Lifecycle::HostGameListenerSize,
	                                               .events = D2RL::Lifecycle::HostEventBit(D2RL::Lifecycle::HostEventKind::HostGameStarted),
	                                               .callback = OnGame};
	D2RL::Lifecycle::ListenerHandle handle = D2RL::Lifecycle::InvalidHandle, gameHandle = D2RL::Lifecycle::InvalidHandle;
	if (g_game.lifecycle->registerHostGameListener(g_game.context, &games, &gameHandle) != D2RL::Lifecycle::Result::Success) {
		return "D2RLoader refused the game start listener";
	}
	if (g_game.lifecycle->registerMonsterDeathListener(g_game.context, &listener, &handle) != D2RL::Lifecycle::Result::Success) {
		(void)g_game.lifecycle->unregisterListener(g_game.context, gameHandle);
		return "D2RLoader refused the monster death listener";
	}
	hooks.Wrap(operate, reinterpret_cast<void*>(&OnOperate), reinterpret_cast<void**>(&g_operate));
	hooks.RedirectCall(item + ItemCallAt, reinterpret_cast<void*>(&FindForgeItem));
	hooks.RedirectCall(weapon + WeaponCallAt, reinterpret_cast<void*>(&WeaponInHand));
	hooks.RedirectCall(cain + CainCallAt, reinterpret_cast<void*>(&CainSoulstone));
	const char* why = hooks.Commit();
	if (why != nullptr) {
		(void)g_game.lifecycle->unregisterMonsterDeathListener(g_game.context, handle);
		(void)g_game.lifecycle->unregisterListener(g_game.context, gameHandle);
	}
	return why;
}

}  // namespace qs
