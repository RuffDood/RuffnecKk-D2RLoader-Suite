#pragma once

// Entry classification for game functions that MapSense only calls: their entry may carry an
// inline hook (D2RLoader's own detours on 1.3.1 and 1.4, or another plugin's). Admission of a
// function is decided by GameSites (game_sites.hpp: Found, Hooked), which finds it by its bytes
// and accepts every hook form the matcher knows; this header does not admit functions itself.

#include <D2RLPlugin/api.h>

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>

namespace RuffnecKk::MapSense::Detail {

enum class FunctionEntryKind { Original, JumpRel32, JumpIndirect, Unknown };

struct FunctionEntry final {
    FunctionEntryKind kind{FunctionEntryKind::Unknown};
    // JumpRel32: the jump target. JumpIndirect: the address of the pointer slot it jumps through.
    std::uintptr_t address{};
};

// live and original cover the entry span only.
[[nodiscard]] constexpr auto ClassifyFunctionEntry(
        std::span<const std::uint8_t> live,
        std::span<const std::uint8_t> original,
        std::uintptr_t entryAddress) noexcept -> FunctionEntry {
    if (live.size() == original.size()
        && std::equal(live.begin(), live.end(), original.begin())) {
        return {FunctionEntryKind::Original, entryAddress};
    }
    const auto displacement = [&live](std::size_t at) noexcept -> std::int32_t {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(live[at])
            | (static_cast<std::uint32_t>(live[at + 1U]) << 8U)
            | (static_cast<std::uint32_t>(live[at + 2U]) << 16U)
            | (static_cast<std::uint32_t>(live[at + 3U]) << 24U));
    };
    if (live.size() >= 5U && live[0] == 0xE9U) {  // jmp rel32
        return {FunctionEntryKind::JumpRel32,
            entryAddress + 5U + static_cast<std::uintptr_t>(
                static_cast<std::intptr_t>(displacement(1U)))};
    }
    if (live.size() >= 6U && live[0] == 0xFFU && live[1] == 0x25U) {  // jmp [rip+disp32]
        return {FunctionEntryKind::JumpIndirect,
            entryAddress + 6U + static_cast<std::uintptr_t>(
                static_cast<std::intptr_t>(displacement(2U)))};
    }
    return {};
}

[[nodiscard]] inline auto IsExecutableAddress(const void* address) noexcept -> bool {
    if (address == nullptr) return false;
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(address, &region, sizeof(region)) == 0U
            || region.State != MEM_COMMIT) {
        return false;
    }
    const auto protection = region.Protect & 0xFFU;
    return protection == PAGE_EXECUTE
        || protection == PAGE_EXECUTE_READ
        || protection == PAGE_EXECUTE_READWRITE
        || protection == PAGE_EXECUTE_WRITECOPY;
}

[[nodiscard]] inline auto IsReadableAddress(const void* address, std::size_t size) noexcept -> bool {
    if (address == nullptr) return false;
    MEMORY_BASIC_INFORMATION region{};
    if (VirtualQuery(address, &region, sizeof(region)) == 0U
            || region.State != MEM_COMMIT
            || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0U) {
        return false;
    }
    const auto begin = reinterpret_cast<std::uintptr_t>(address);
    const auto regionEnd = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
    return begin <= regionEnd && size <= regionEnd - begin;
}

} // namespace RuffnecKk::MapSense::Detail
