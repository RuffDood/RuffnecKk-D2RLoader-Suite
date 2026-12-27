// What the shortcuts share: the SDK services, quest flags, and one transaction of hooks per shortcut.
#pragma once

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/data_tables.h>
#include <D2RLPlugin/lifecycle.h>
#include <D2RLPlugin/localization.h>
#include <D2RLPlugin/mutations.h>
#include <D2RLPlugin/resources.h>
#include <D2RLPlugin/sounds.h>
#include <D2RLPlugin/threads.h>
#include <D2RLPlugin/units.h>
#include <D2RLPlugin/world.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace qs {

struct Game {
	const D2RL::PluginContext* context = nullptr;
	const D2RL::UnitService* units = nullptr;
	const D2RL::WorldService* world = nullptr;
	const D2RL::MutationService* mutations = nullptr;
	const D2RL::LifecycleService* lifecycle = nullptr;
	const D2RL::ThreadService* threads = nullptr;
	const D2RL::ResourceService* resources = nullptr;
	const D2RL::DataTableService* tables = nullptr;
	const D2RL::LocalizationService* text = nullptr;
	const D2RL::SoundService* sounds = nullptr;
};
extern Game g_game;

void Info(const char* format, ...) noexcept;
void Warn(const char* format, ...) noexcept;

template <class T>
auto At(const void* object, size_t offset) noexcept -> T {
	T value;
	std::memcpy(&value, static_cast<const std::byte*>(object) + offset, sizeof(value));
	return value;
}

template <class T>
void Put(void* object, size_t offset, T value) noexcept {
	std::memcpy(static_cast<std::byte*>(object) + offset, &value, sizeof(value));
}

// A quest's flags in the host's own record of a player. `known` is false when it cannot be read; the game's own rule stands then.
// Inside a native hook WorldService::getQuestFlag reads the client's copy, which the host updates later and which holds only the
// local player (seen in game on 2026-12-27). So the hooks read the record with the game's own two functions.
struct QuestFlags {
	bool known = false;
	bool granted = false;
	bool pending = false;
};
auto FindQuestRecords() noexcept -> bool;
auto ReadFlags(const void* game, const void* player, uint32_t quest) noexcept -> QuestFlags;

// The Golden Bird scroll callback from 18 bytes past its start, so a hook on its first bytes does not hide it. It reads the
// player's data, then a quest flag, with the two functions that ReadFlags uses.
inline constexpr const char* ScrollPattern =
    "44 0f b7 72 28 48 8b f1 48 8b 4a 18 48 8b fa 0f b7 6a 30 "
    "48 8b 1a e8 ?? ?? ?? ?? 44 0f b6 83 04 01 00 00 4a 8b 5c c0 40 45 33 c0 48 8b cb 41 8d 50 14 e8 ?? ?? ?? ??";
inline constexpr int ScrollStart = -18;

// Hooks that apply together or not at all. Each address comes from a byte pattern with exactly one match.
class Hooks {
public:
	Hooks() noexcept;
	~Hooks();
	Hooks(const Hooks&) = delete;
	auto operator=(const Hooks&) -> Hooks& = delete;

	// The RVA of the one match plus `offset`, or 0. A negative offset must land on a function start.
	auto Find(const char* pattern, int offset = 0) noexcept -> uint64_t;
	// The function that the call instruction at `callRva` runs, or 0.
	static auto CallTarget(uint64_t callRva) noexcept -> uint64_t;
	void Wrap(uint64_t functionRva, void* wrapper, void** next) noexcept;
	void RedirectCall(uint64_t callRva, void* replacement) noexcept;
	// Null on success, else what failed.
	auto Commit() noexcept -> const char*;

private:
	struct Wrapped {
		D2RL::Mutations::OperationHandle operation;
		void** next;
	};
	D2RL::Mutations::TransactionHandle transaction_ = D2RL::Mutations::InvalidTransactionHandle;
	const char* failed_ = nullptr;
	Wrapped wrapped_[4] {};
	int wraps_ = 0;
};

// Each returns null when the shortcut is on, else why it is off.
auto InstallGoldenBird() noexcept -> const char*;
auto InstallMeshif() noexcept -> const char*;
auto InstallHellforge() noexcept -> const char*;
auto InstallAnya() noexcept -> const char*;

// Replaces the quest lines that no longer fit, and mutes their recordings while the new text shows.
void InstallText(bool goldenBird, bool hellforge, bool anya) noexcept;

}  // namespace qs
