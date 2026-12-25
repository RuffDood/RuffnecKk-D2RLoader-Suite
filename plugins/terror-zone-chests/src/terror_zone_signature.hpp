// Finds D2R's own "is this level terrorized?" test. The SDK has no call for it.
#pragma once

#include <D2RLPlugin/native_types.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace RuffnecKk::TerrorZoneChests {

// (game, level ID) -> true when the level is in the active Terror Zone.
using InTerrorZoneFn = bool(__fastcall*)(D2RL::Native::Game*, std::int32_t) noexcept;

inline constexpr std::int16_t Any = -1;
// Function start: saves rbx and rdi, then keeps the game in rdi and the level ID in ebx.
inline constexpr std::array<std::uint8_t, 15> Prologue{
    0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xF9, 0x8B, 0xDA};
// The code right after it: loads the game's Terror Zone data, calls one function and tests the result.
inline constexpr std::array<std::int16_t, 17> Body{
    0x48, 0x8B, 0x89, 0xD0, 0x01, 0x00, 0x00, 0xE8, Any, Any, Any, Any, 0x48, 0x85, 0xC0, 0x74, 0x53};

inline auto IsBody(const std::uint8_t* at) noexcept -> bool {
    for (std::size_t i = 0; i < Body.size(); ++i) {
        if (Body[i] != Any && at[i] != Body[i]) {
            return false;
        }
    }
    return true;
}

// The untouched function start, or a jump that another plugin's hook put there.
inline auto IsEntry(const std::uint8_t* at) noexcept -> bool {
    return std::memcmp(at, Prologue.data(), Prologue.size()) == 0 || at[0] == 0xE9 || (at[0] == 0xFF && at[1] == 0x25);
}

// Returns null unless the code matches at exactly one place in the loaded game image.
inline auto FindInTerrorZone(std::uintptr_t exeBase) noexcept -> InTerrorZoneFn {
    if (exeBase == 0) {
        return nullptr;
    }
    const auto* const image = reinterpret_cast<const std::uint8_t*>(exeBase);
    const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return nullptr;
    }
    const auto* const nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return nullptr;
    }
    const std::uint8_t* found = nullptr;
    const auto* section = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        const std::size_t size = section->Misc.VirtualSize;
        if ((section->Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0 || size < Prologue.size() + Body.size()) {
            continue;
        }
        const std::uint8_t* at = image + section->VirtualAddress + Prologue.size();
        const std::uint8_t* const last = image + section->VirtualAddress + size - Body.size();
        while (at <= last) {
            at = static_cast<const std::uint8_t*>(std::memchr(at, Body[0], static_cast<std::size_t>(last - at) + 1));
            if (at == nullptr) {
                break;
            }
            if (IsBody(at)) {
                if (found != nullptr) {
                    return nullptr;
                }
                found = at;
            }
            ++at;
        }
    }
    if (found == nullptr || !IsEntry(found - Prologue.size())) {
        return nullptr;
    }
    return reinterpret_cast<InTerrorZoneFn>(reinterpret_cast<std::uintptr_t>(found - Prologue.size()));
}

}  // namespace RuffnecKk::TerrorZoneChests
