#pragma once

// Game functions that MapSense only calls: their entry may carry an inline hook (D2RLoader's own
// detours on 1.3.1 and 1.4, or another plugin's), so it is accepted as either the original bytes
// or a jump to executable code. The bytes after the entry span must be exactly the game's code.
// No build stamp, loader version or D2RCore build is consulted.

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

enum class GameFunctionAdmission { Original, Hooked, Refused };

// Checks the function at rva against the game's own code: bytes [entrySpan, size) must equal
// original exactly; bytes [0, entrySpan) are the original or a jump to executable code. Logs one
// warning naming the function when it is refused.
[[nodiscard]] inline auto AdmitGameFunction(
        const D2RL::PluginContext* context,
        const char* name,
        std::uintptr_t rva,
        std::span<const std::uint8_t> original,
        std::size_t entrySpan) noexcept -> GameFunctionAdmission {
    const auto refuse = [&](const char* why) noexcept {
        char message[256]{};
        std::snprintf(message, sizeof(message),
            "MapSense: game function %s (RVA 0x%06llX) %s; refused.",
            name, static_cast<unsigned long long>(rva), why);
        context->LogWarn(message);
        return GameFunctionAdmission::Refused;
    };
    if (context == nullptr || context->exeBase == 0U
        || entrySpan == 0U || entrySpan >= original.size()) {
        return GameFunctionAdmission::Refused;
    }
    const auto entryAddress = static_cast<std::uintptr_t>(context->exeBase) + rva;
    if (!IsExecutableAddress(reinterpret_cast<const void*>(entryAddress))) {
        return refuse("is not in executable memory");
    }
    if (!context->CheckExpectedBytes(rva + entrySpan, original.data() + entrySpan,
            static_cast<std::uint32_t>(original.size() - entrySpan))) {
        return refuse("differs from the game's code after its entry");
    }
    std::array<std::uint8_t, 16U> live{};
    if (entrySpan > live.size()) return GameFunctionAdmission::Refused;
    std::memcpy(live.data(), reinterpret_cast<const void*>(entryAddress), entrySpan);
    const auto entry = ClassifyFunctionEntry(
        std::span<const std::uint8_t>{live.data(), entrySpan},
        original.first(entrySpan), entryAddress);
    std::uintptr_t target{};
    switch (entry.kind) {
    case FunctionEntryKind::Original:
        return GameFunctionAdmission::Original;
    case FunctionEntryKind::JumpRel32:
        target = entry.address;
        break;
    case FunctionEntryKind::JumpIndirect:
        if (IsReadableAddress(reinterpret_cast<const void*>(entry.address), sizeof(target))) {
            std::memcpy(&target, reinterpret_cast<const void*>(entry.address), sizeof(target));
        }
        break;
    case FunctionEntryKind::Unknown:
        break;
    }
    if (!IsExecutableAddress(reinterpret_cast<const void*>(target))) {
        return refuse("is changed at its entry and not by a jump to executable code");
    }
    return GameFunctionAdmission::Hooked;
}

} // namespace RuffnecKk::MapSense::Detail
