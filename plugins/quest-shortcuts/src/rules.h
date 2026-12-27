// The decisions of each shortcut, free of game code so the tests can run them.
#pragma once

#include <cstdint>

namespace qs {

inline constexpr uint32_t FlagGranted = 0;  // the reward was paid, the quest is complete
inline constexpr uint32_t FlagPending = 1;  // the goal is done, the reward waits

namespace goldenbird {
inline constexpr uint32_t Quest = 0x14;           // row of the player's quest record
inline constexpr uint16_t Alkor = 0xfe;           // monstats rows
inline constexpr uint16_t Meshif = 0x108;
inline constexpr uint16_t HandInMessage = 0x216;  // Alkor takes the Golden Bird
inline constexpr uint16_t ClaimMessage = 0x21a;   // Alkor gives the Potion of Life
inline constexpr uint16_t TradeMessage = 0x211;   // Meshif takes the Jade Figurine and gives the Golden Bird

constexpr auto IsHandIn(uint16_t npc, uint16_t message) noexcept -> bool { return npc == Alkor && message == HandInMessage; }
constexpr auto IsOpen(bool granted, bool pending) noexcept -> bool { return !granted && !pending; }
// Only the hand-in that made the reward pending pays it. An older pending reward keeps its own line.
constexpr auto PaysNow(bool openBefore, bool grantedNow, bool pendingNow) noexcept -> bool { return openBefore && pendingNow && !grantedNow; }
// Meshif's trade runs before Alkor picks his line. Without the figurine the trade does nothing.
constexpr auto SwapsAt(uint16_t npc, bool granted, bool pending) noexcept -> bool { return npc == Alkor && IsOpen(granted, pending); }
}  // namespace goldenbird

namespace meshif {
inline constexpr uint32_t Quest = 0xe;           // The Seven Tombs
inline constexpr uint32_t FlagTalkToJerhyn = 3;  // set by Tyrael's portal home
inline constexpr uint32_t FlagTalkToMeshif = 4;  // set by Jerhyn's line

constexpr auto SkipsJerhyn(bool granted, bool talkToJerhyn) noexcept -> bool { return talkToJerhyn && !granted; }
}  // namespace meshif

namespace anya {
inline constexpr int32_t Quest = 0x21;  // quest object: Prison of Ice

enum class Touch {
	Stock,   // the game's own answer stands
	Thaw,    // no potion: thaw her as if the player had one
	Nothing  // this player already freed her: no line that asks for a potion
};

constexpr auto OnTouch(bool hasPotion, bool known, bool granted, bool pending) noexcept -> Touch {
	if (hasPotion || !known) {
		return Touch::Stock;
	}
	return granted || pending ? Touch::Nothing : Touch::Thaw;
}
}  // namespace anya

namespace hellforge {
inline constexpr int32_t Quest = 0x18;         // quest object: Hell's Forge
inline constexpr uint32_t QuestRow = 0x1b;     // row of the player's quest record
inline constexpr uint32_t Hephasto = 409;      // monstats row
inline constexpr int32_t ModeEmpty = 0;        // no soulstone on the forge
inline constexpr int32_t ModeStone = 2;        // the soulstone lies on it
inline constexpr int32_t ModeBroken = 3;
inline constexpr int32_t StrikesBeforeLast = 2;  // the game breaks the forge on the third strike

constexpr auto BreaksOnClick(bool questOpen, bool granted, bool pending, bool hephastoDead, int32_t mode) noexcept -> bool {
	return questOpen && !granted && !pending && hephastoDead && mode == ModeEmpty;
}
// The client sends no click on a forge that holds the soulstone to a player without the hammer. So the forge takes no stone
// while Hephasto lives, and one click after his death breaks it.
constexpr auto RefusesStone(bool hephastoDead, int32_t mode) noexcept -> bool { return !hephastoDead && mode == ModeEmpty; }
}  // namespace hellforge

}  // namespace qs
