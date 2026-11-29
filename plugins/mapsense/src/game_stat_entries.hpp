#pragma once

// GetUnitStat and GetUnitAlignment, called through the game's own entries (0x2F5020, 0x2F4190).
//
// D2RLoader replaces the first 10 bytes of both with `jmp [slot]` + 4 NOPs into D2RCore, and
// other plugins may redirect the slot or hook further (Reimagined Maps, Max Life). MapSense only
// calls the entry, so whatever the loader and those plugins route there runs, exactly as for the
// game itself. Each function is checked by the game's code after the 10-byte span; the entry may
// be the original code or a jump to executable code (game_function_entry.hpp). Nothing in D2RCore
// is read or checked, so a new D2RCore build (D2RLoader 1.4) needs no change here.

#include "game_function_entry.hpp"

#include <D2RLPlugin/api.h>

#include <array>
#include <cstdint>

namespace RuffnecKk::MapSense::Detail {

inline constexpr std::uintptr_t GameGetUnitStatRva = 0x2F5020;
inline constexpr std::uintptr_t GameGetUnitAlignmentRva = 0x2F4190;
inline constexpr std::size_t GameStatEntrySpan = 10U;

// The game's own code from each entry (D2R 3.4.95041); identical in the D2RLoader 1.3.1 and
// 1.4.0 preview.9 images after the 10-byte span.
inline constexpr std::array<std::uint8_t, 64> GameGetUnitStatCode{
    0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89,
    0x74, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x41, 0x0F, 0xB7, 0xE8,
    0x8B, 0xFA, 0x48, 0x8B, 0xD9, 0x48, 0x85, 0xC9, 0x75, 0x2A, 0x88, 0x4C,
    0x24, 0x30, 0x48, 0x8D, 0x4C, 0x24, 0x30, 0xE8, 0xA0, 0xD5, 0xFF, 0xFF,
    0x84, 0xC0, 0x74, 0x01, 0xCC, 0x33, 0xC0, 0x48, 0x8B, 0x5C, 0x24, 0x38,
    0x48, 0x8B, 0x6C, 0x24};
inline constexpr std::array<std::uint8_t, 64> GameGetUnitAlignmentCode{
    0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x48,
    0x83, 0xEC, 0x30, 0x48, 0x8B, 0xF1, 0x48, 0x85, 0xC9, 0x75, 0x13, 0x88,
    0x4C, 0x24, 0x40, 0x48, 0x8D, 0x4C, 0x24, 0x40, 0xE8, 0xEB, 0xD6, 0xFF,
    0xFF, 0xE9, 0x74, 0x01, 0x00, 0x00, 0xE8, 0xB1, 0x76, 0x05, 0x00, 0x48,
    0x85, 0xC0, 0x0F, 0x84, 0x6B, 0x01, 0x00, 0x00, 0x48, 0x8B, 0xCE, 0xE8,
    0x00, 0x78, 0x05, 0x00};

class GameStatEntries final {
public:
    // Logs one line per refused function. Both must pass.
    [[nodiscard]] auto Bind(const D2RL::PluginContext* context) noexcept -> bool {
        Reset();
        if (context == nullptr || context->exeBase == 0U) return false;
        const auto stat = AdmitGameFunction(context, "GetUnitStat",
            GameGetUnitStatRva, GameGetUnitStatCode, GameStatEntrySpan);
        const auto alignment = AdmitGameFunction(context, "GetUnitAlignment",
            GameGetUnitAlignmentRva, GameGetUnitAlignmentCode, GameStatEntrySpan);
        if (stat == GameFunctionAdmission::Refused
            || alignment == GameFunctionAdmission::Refused) {
            return false;
        }
        const auto base = static_cast<std::uintptr_t>(context->exeBase);
        getUnitStat_ = reinterpret_cast<GetUnitStatFn>(base + GameGetUnitStatRva);
        getUnitAlignment_ = reinterpret_cast<GetUnitAlignmentFn>(base + GameGetUnitAlignmentRva);
        return true;
    }

    void Reset() noexcept {
        getUnitStat_ = nullptr;
        getUnitAlignment_ = nullptr;
    }

    [[nodiscard]] auto IsBound() const noexcept -> bool {
        return getUnitStat_ != nullptr && getUnitAlignment_ != nullptr;
    }

    [[nodiscard]] auto GetUnitStat(void* unit, std::int32_t stat, std::uint16_t layer) const noexcept
            -> std::int32_t {
        // The layer is passed zero-extended to 32 bits: the game's code reads its low 16 bits,
        // a wide redirect reads all 32.
        return getUnitStat_(unit, stat, static_cast<std::uint32_t>(layer));
    }

    [[nodiscard]] auto GetUnitAlignment(void* unit) const noexcept -> std::int32_t {
        return getUnitAlignment_(unit);
    }

private:
    using GetUnitStatFn = std::int32_t(__fastcall*)(void*, std::int32_t, std::uint32_t) noexcept;
    using GetUnitAlignmentFn = std::int32_t(__fastcall*)(void*) noexcept;

    GetUnitStatFn getUnitStat_{};
    GetUnitAlignmentFn getUnitAlignment_{};
};

} // namespace RuffnecKk::MapSense::Detail
