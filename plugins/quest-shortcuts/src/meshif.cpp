// The Seven Tombs: Meshif sails without a talk with Jerhyn first.
//
// After Duriel the player's record says "talk to Jerhyn" (flag 3). Jerhyn's line only moves it to "talk to Meshif" (flag 4).
// This makes the same move for each player of the host's game, about once a second, so it also covers a character who loads or
// joins at that step. The game then does the rest: the quest log, Meshif's "!" and the trip. SDK services only, no hook.
#include "game.h"
#include "rules.h"

namespace qs {
namespace {

auto Set(D2RL::UnitHandle player, uint32_t flag, bool value) noexcept -> bool {
	return g_game.world->setQuestFlag(g_game.context, player, meshif::Quest, flag, value) == D2RL::World::Result::Success;
}

auto __cdecl OnPlayer(const D2RL::PluginContext* context, const D2RL::Units::PlayerInfo* info, void*) noexcept -> D2RL::Units::Visit {
	bool granted = true, jerhyn = false;
	if (g_game.world->getQuestFlag(context, info->unit, meshif::Quest, FlagGranted, &granted) == D2RL::World::Result::Success &&
	    g_game.world->getQuestFlag(context, info->unit, meshif::Quest, meshif::FlagTalkToJerhyn, &jerhyn) == D2RL::World::Result::Success &&
	    meshif::SkipsJerhyn(granted, jerhyn)) {
		// Meshif's flag first: if the second write fails, both NPCs still have their line and the next pass tries again.
		if (Set(info->unit, meshif::FlagTalkToMeshif, true) && Set(info->unit, meshif::FlagTalkToJerhyn, false)) {
			Info("meshif: Meshif is ready to sail, Jerhyn is skipped");
		}
	}
	return D2RL::Units::Visit::Continue;
}

void __cdecl OnFrame(const D2RL::PluginContext* context, const D2RL::Threads::HostFrameEvent*, void*) noexcept {
	(void)g_game.units->forEachPlayer(context, OnPlayer, nullptr, nullptr);
}

}  // namespace

auto InstallMeshif() noexcept -> const char* {
	if (!D2RL::HasThreadServiceField(g_game.threads, D2RL::ThreadServiceRegisterHostFrameCallbackFieldEnd)) {
		return "D2RLoader has no host frame callback";
	}
	const D2RL::Threads::HostFrameCallbackRegistration registration {
	    .structSize = D2RL::Threads::HostFrameCallbackRegistrationSize, .everyFrames = 25, .callback = OnFrame};
	D2RL::Threads::CallbackHandle handle = D2RL::Threads::InvalidCallbackHandle;
	return g_game.threads->registerHostFrameCallback(g_game.context, &registration, &handle) == D2RL::Threads::Result::Success
	           ? nullptr
	           : "D2RLoader refused the host frame callback";
}

}  // namespace qs
