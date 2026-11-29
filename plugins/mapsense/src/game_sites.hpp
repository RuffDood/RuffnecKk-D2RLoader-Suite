#pragma once

// MapSense's game code, found by its own bytes (MapSense Fork, stage 5).
//
// Every game function, code site and global MapSense uses is an entry of the generated table
// patterns/game_patterns.h (made from patterns/patterns.toml by tools/game-patterns). Resolve()
// finds them all once at load: first at the known place, else by one search of the game's code.
// A site found zero times or more than once is missing; each feature checks its own sites with
// Require() and stays off, naming them, when one is missing. No build stamp, loader version or
// D2RCore build is consulted, and nothing is written.

#include "game_features.hpp"
#include "game_patterns.h"

#include <D2RLPlugin/api.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace RuffnecKk::MapSense::GameSites {

namespace Table = ::mapsense_patterns;
using Id = Table::Id;
using Feature = Table::Feature;

// The RVA of each site as found (0 = missing). Constant-initialised, so a file may bind a
// namespace-scope reference to an element (`const std::uintptr_t& XRva = GameSites::Rva(...)`)
// and read the found value after Resolve().
extern std::uintptr_t FoundRva[Table::Count];

[[nodiscard]] constexpr auto Rva(Id id) noexcept -> const std::uintptr_t& {
    return FoundRva[id];
}

// Finds every site in the game image at context->exeBase and logs the result: one line per site
// that moved, is missing or was found more than once, and one line per feature.
void Resolve(const D2RL::PluginContext* context) noexcept;

[[nodiscard]] auto Found(Id id) noexcept -> bool;
// A jump hook (the loader's or another plugin's) stands at the function's entry.
[[nodiscard]] auto Hooked(Id id) noexcept -> bool;
// Every site of the feature was found.
[[nodiscard]] auto Ready(Feature feature) noexcept -> bool;
// Every table feature a user-facing feature needs was found (game_features.hpp).
[[nodiscard]] auto Available(GameFeatures::User feature) noexcept -> bool;

// Expected bytes for a loader call (InstallInlineHook / PatchNop) at site + offset: `original`
// where the pattern compares bytes, the live game bytes where it leaves them out (call and jump
// distances, which change when code moves). Returns false (out untouched) when the site is
// missing or the range is not readable.
[[nodiscard]] auto ExpectedBytes(Id id, std::size_t offset,
        std::span<const std::uint8_t> original,
        std::span<std::uint8_t> out) noexcept -> bool;

// For unit tests that fake a game image: every site counts as found at its known place in the
// `size` bytes at base (nothing is matched).
void AssumeKnownPlacesForTests(std::uintptr_t base, std::size_t size) noexcept;

} // namespace RuffnecKk::MapSense::GameSites
