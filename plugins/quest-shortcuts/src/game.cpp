#include "game.h"

#include "sig.h"

#include <cstdarg>
#include <cstdio>

namespace qs {

namespace mt = D2RL::Mutations;

Game g_game;

void Info(const char* format, ...) noexcept {
	char line[512];
	va_list args;
	va_start(args, format);
	std::vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	g_game.context->LogInfo(line);
}

void Warn(const char* format, ...) noexcept {
	char line[512];
	va_list args;
	va_start(args, format);
	std::vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	g_game.context->LogWarn(line);
}

namespace {

constexpr uint32_t PlayerDataCallAt = 22, QuestFlagCallAt = 50;  // in ScrollPattern
constexpr size_t GameDifficulty = 0x104;                         // uint8; both offsets are in ScrollPattern's own bytes
constexpr size_t PlayerQuests = 0x40;                            // one quest record per difficulty

using PlayerDataFn = const void* (*)(const void* player) noexcept;
using QuestFlagFn = int32_t (*)(const void* record, uint32_t quest, uint32_t flag) noexcept;
PlayerDataFn g_playerData = nullptr;
QuestFlagFn g_questFlag = nullptr;

}  // namespace

auto FindQuestRecords() noexcept -> bool {
	uint64_t scroll = 0;
	if (sigscan::ScanUnique(g_game.context->exeBase, ScrollPattern, 0, &scroll) != 1) {
		return false;
	}
	g_playerData = reinterpret_cast<PlayerDataFn>(Hooks::CallTarget(scroll + PlayerDataCallAt));
	g_questFlag = reinterpret_cast<QuestFlagFn>(Hooks::CallTarget(scroll + QuestFlagCallAt));
	return g_playerData != nullptr && g_questFlag != nullptr;
}

auto ReadFlags(const void* game, const void* player, uint32_t quest) noexcept -> QuestFlags {
	const void* data = game == nullptr || player == nullptr ? nullptr : g_playerData(player);
	const uint8_t difficulty = data == nullptr ? uint8_t {3} : At<uint8_t>(game, GameDifficulty);
	const void* record = difficulty > 2 ? nullptr : At<const void*>(data, PlayerQuests + difficulty * sizeof(void*));
	if (record == nullptr) {
		return {};
	}
	return {.known = true, .granted = g_questFlag(record, quest, 0) != 0, .pending = g_questFlag(record, quest, 1) != 0};
}

Hooks::Hooks() noexcept {
	if (g_game.mutations->beginTransaction(g_game.context, &transaction_) != mt::Result::Success) {
		failed_ = "D2RLoader refused a hook transaction";
	}
}

Hooks::~Hooks() {
	if (transaction_ != mt::InvalidTransactionHandle) {
		(void)g_game.mutations->cancelTransaction(g_game.context, transaction_);
	}
}

auto Hooks::Find(const char* pattern, int offset) noexcept -> uint64_t {
	uint64_t rva = 0;
	if (sigscan::ScanUnique(g_game.context->exeBase, pattern, offset, &rva) != 1) {
		failed_ = "this game version is not supported";
		return 0;
	}
	return rva;
}

auto Hooks::CallTarget(uint64_t callRva) noexcept -> uint64_t {
	const auto* call = reinterpret_cast<const uint8_t*>(g_game.context->exeBase + callRva);
	if (callRva == 0 || call[0] != 0xe8) {
		return 0;
	}
	return g_game.context->exeBase + callRva + 5 + static_cast<int64_t>(At<int32_t>(call, 1));
}

void Hooks::Wrap(uint64_t functionRva, void* wrapper, void** next) noexcept {
	if (failed_ != nullptr) {
		return;
	}
	const mt::FunctionWrapRequest request {.structSize = mt::FunctionWrapRequestSize, .functionRva = functionRva, .wrapper = wrapper};
	mt::OperationHandle operation = mt::InvalidOperationHandle;
	if (wraps_ == 4 || g_game.mutations->stageFunctionWrap(g_game.context, transaction_, &request, &operation) != mt::Result::Success) {
		failed_ = "D2RLoader refused a function wrap";
		return;
	}
	wrapped_[wraps_++] = {operation, next};
}

void Hooks::RedirectCall(uint64_t callRva, void* replacement) noexcept {
	if (failed_ != nullptr) {
		return;
	}
	const mt::Rel32PatchRequest request {
	    .structSize = mt::Rel32PatchRequestSize,
	    .rva = callRva,
	    .expected = reinterpret_cast<const void*>(g_game.context->exeBase + callRva),
	    .expectedSize = 5,
	    .kind = D2RL::Rel32PatchKind::Call,
	    .targetRva = reinterpret_cast<uint64_t>(replacement) - g_game.context->exeBase,
	    .size = 5,
	};
	mt::OperationHandle operation = mt::InvalidOperationHandle;
	if (CallTarget(callRva) == 0 ||
	    g_game.mutations->stageRel32Patch(g_game.context, transaction_, &request, &operation) != mt::Result::Success) {
		failed_ = "D2RLoader refused a call patch";
	}
}

auto Hooks::Commit() noexcept -> const char* {
	if (failed_ != nullptr) {
		return failed_;
	}
	mt::CommitResult result {.structSize = mt::CommitResultSize};
	if (g_game.mutations->commit(g_game.context, transaction_, &result) != mt::Result::Success) {
		Warn("hook commit failed: result %u, reason %u, other plugin '%.63s'", static_cast<uint32_t>(result.result),
		     static_cast<uint32_t>(result.failureReason), result.ownerPluginId);
		return "the game code is changed or in use by another plugin";
	}
	const auto transaction = transaction_;
	transaction_ = mt::InvalidTransactionHandle;  // committed: it stays until the plugin unloads
	for (int i = 0; i < wraps_; ++i) {
		if (g_game.mutations->getFunctionWrapNext(g_game.context, transaction, wrapped_[i].operation, wrapped_[i].next) !=
		    mt::Result::Success) {
			if (g_game.mutations->revertTransaction(g_game.context, transaction) != mt::Result::Success) {
				Warn("D2RLoader could not take the hooks back; restart the game");
			}
			return "D2RLoader gave no original function";
		}
	}
	return nullptr;
}

}  // namespace qs
