// Golden Bird: Alkor takes the Jade Figurine and pays the Potion of Life in one talk.
//
// Two callbacks of the quest run on the host. The scroll callback runs what a dialogue line does; the chooser picks the line an
// NPC offers. Before Alkor's choice, Meshif's own trade runs through the scroll callback: figurine out, Golden Bird in. When the
// hand-in made the reward pending, the game's own payout runs in the same talk. The game keeps every check, item and party rule.
// No SDK 0.6.0 service runs a quest's dialogue action, so both callbacks are wrapped.
#include "game.h"
#include "rules.h"

namespace qs {
namespace {

namespace gb = goldenbird;

constexpr size_t UnitClass = 0x04;  // uint32: the monstats row of an NPC

struct QuestEvent {
	void* game;
	std::byte reserved08[8];
	void* npc;
	void* player;
	std::byte reserved20[8];
	uint16_t npcClass;  // the scroll callback's; the chooser has a pointer here
	std::byte reserved2a[6];
	uint16_t message;
};
static_assert(offsetof(QuestEvent, npc) == 0x10 && offsetof(QuestEvent, player) == 0x18);
static_assert(offsetof(QuestEvent, npcClass) == 0x28 && offsetof(QuestEvent, message) == 0x30);

using ScrollFn = void (*)(void* quest, const void* event) noexcept;
using ChooserFn = uint64_t (*)(void* quest, const void* event) noexcept;
ScrollFn g_scroll = nullptr;
ChooserFn g_chooser = nullptr;

// From 26 bytes past its start.
constexpr const char* ChooserPattern =
    "48 8b 1a 48 8b e9 48 8b 4a 18 48 8b f2 "
    "e8 ?? ?? ?? ?? 44 0f b6 83 04 01 00 00 4e 8b 74 c0 40 45 33 c0 49 8b ce 41 8d 50 14 e8 ?? ?? ?? ??";
constexpr int ChooserStart = -26;

// The same talk with another NPC's line.
auto Line(const void* event, uint16_t npcClass, uint16_t message) noexcept -> QuestEvent {
	return {.game = At<void*>(event, offsetof(QuestEvent, game)),
	        .npc = At<void*>(event, offsetof(QuestEvent, npc)),
	        .player = At<void*>(event, offsetof(QuestEvent, player)),
	        .npcClass = npcClass,
	        .message = message};
}

void OnScroll(void* quest, const void* event) noexcept {
	if (quest == nullptr || event == nullptr ||
	    !gb::IsHandIn(At<uint16_t>(event, offsetof(QuestEvent, npcClass)), At<uint16_t>(event, offsetof(QuestEvent, message)))) {
		g_scroll(quest, event);
		return;
	}
	const QuestEvent claim = Line(event, gb::Alkor, gb::ClaimMessage);
	const QuestFlags before = ReadFlags(claim.game, claim.player, gb::Quest);
	g_scroll(quest, event);
	const QuestFlags after = ReadFlags(claim.game, claim.player, gb::Quest);
	if (before.known && after.known && gb::PaysNow(gb::IsOpen(before.granted, before.pending), after.granted, after.pending)) {
		g_scroll(quest, &claim);
		Info("golden-bird: Alkor paid in the same talk");
	}
}

auto OnChoose(void* quest, const void* event) noexcept -> uint64_t {
	if (quest != nullptr && event != nullptr) {
		const QuestEvent trade = Line(event, gb::Meshif, gb::TradeMessage);
		if (trade.npc != nullptr && At<uint32_t>(trade.npc, UnitClass) == gb::Alkor) {
			const QuestFlags flags = ReadFlags(trade.game, trade.player, gb::Quest);
			if (flags.known && gb::SwapsAt(gb::Alkor, flags.granted, flags.pending)) {
				g_scroll(quest, &trade);
			}
		}
	}
	return g_chooser(quest, event);
}

}  // namespace

auto InstallGoldenBird() noexcept -> const char* {
	Hooks hooks;
	const uint64_t scroll = hooks.Find(ScrollPattern, ScrollStart), chooser = hooks.Find(ChooserPattern, ChooserStart);
	hooks.Wrap(scroll, reinterpret_cast<void*>(&OnScroll), reinterpret_cast<void**>(&g_scroll));
	hooks.Wrap(chooser, reinterpret_cast<void*>(&OnChoose), reinterpret_cast<void**>(&g_chooser));
	return hooks.Commit();
}

}  // namespace qs
