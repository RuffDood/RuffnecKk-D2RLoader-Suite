// Prison of Ice: one click thaws Anya, with no potion from Malah.
//
// The ice prison's operate asks the game whether the player has Malah's potion. Only that call is redirected. A player who has
// the potion gets the game's own answer and uses it up. A player without it who still needs the quest gets "yes", and the count
// of potions in the game goes up by the one the game is about to take. No item is made, so a full backpack cannot stop it. The
// game itself then thaws her, sets the quest for the party and keeps both rewards in town.
// No SDK 0.6.0 service answers a question inside an object's operate, or runs the thaw.
#include "game.h"
#include "rules.h"

namespace qs {
namespace {

constexpr size_t QuestPotions = 0xf8;  // int32: potions in the game
constexpr size_t QuestRow = 0x2f0;     // uint32: the quest's row in a player's record

// The operate from its quest lookup to the test of the potion call.
constexpr const char* TouchPattern =
    "48 8b 0f 8d 50 21 e8 ?? ?? ?? ?? 48 8b f0 80 b8 20 01 00 00 00 0f 85 ?? ?? ?? ?? 48 8b 57 10 41 b8 69 63 65 20 48 8b 0f "
    "e8 ?? ?? ?? ?? 48 85 c0 75 50";
constexpr uint32_t QuestCallAt = 6, PotionCallAt = 40;
// Where the thaw takes one from the count of potions.
constexpr const char* TakePattern = "ff 8e f8 00 00 00 4c 8d 4c 24 40 48 8b 57 10 41 b8 69 63 65 20 48 8b 0f 88 44 24 41 e8";
constexpr uint64_t TakeAfterTouch = 0xcd;

using QuestDataFn = std::byte* (*)(void* game, int32_t quest) noexcept;
using FindItemFn = void* (*)(void* game, void* player, uint32_t code) noexcept;
QuestDataFn g_questData = nullptr;
FindItemFn g_findItem = nullptr;

// The caller only tests the answer against null.
auto FindPotion(void* game, void* player, uint32_t code) noexcept -> void* {
	if (void* potion = g_findItem(game, player, code); potion != nullptr) {
		return potion;
	}
	std::byte* quest = g_questData(game, anya::Quest);
	const QuestFlags flags = quest == nullptr ? QuestFlags {} : ReadFlags(game, player, At<uint32_t>(quest, QuestRow));
	switch (anya::OnTouch(false, flags.known, flags.granted, flags.pending)) {
		case anya::Touch::Thaw:
			Put(quest, QuestPotions, At<int32_t>(quest, QuestPotions) + 1);
			Info("anya: thawed on touch");
			return quest;
		case anya::Touch::Nothing: return quest;
		case anya::Touch::Stock: break;
	}
	return nullptr;
}

}  // namespace

auto InstallAnya() noexcept -> const char* {
	Hooks hooks;
	const uint64_t touch = hooks.Find(TouchPattern), take = hooks.Find(TakePattern);
	if (touch == 0 || take != touch + TakeAfterTouch) {
		return "this game version is not supported";
	}
	g_questData = reinterpret_cast<QuestDataFn>(Hooks::CallTarget(touch + QuestCallAt));
	g_findItem = reinterpret_cast<FindItemFn>(Hooks::CallTarget(touch + PotionCallAt));
	hooks.RedirectCall(touch + PotionCallAt, reinterpret_cast<void*>(&FindPotion));
	return hooks.Commit();
}

}  // namespace qs
