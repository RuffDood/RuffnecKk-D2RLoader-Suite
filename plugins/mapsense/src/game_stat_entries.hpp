#pragma once

// GetUnitStat and GetUnitAlignment, called through the game's own entries (known at 0x2F5020,
// 0x2F4190; found by their bytes, game_patterns.h).
//
// D2RLoader replaces the first 10 bytes of both with `jmp [slot]` + 4 NOPs into D2RCore, and
// other plugins may redirect the slot or hook further (Reimagined Maps, Max Life). MapSense only
// calls the entry, so whatever the loader and those plugins route there runs, exactly as for the
// game itself. Each pattern leaves the loader's detour out and compares the game's code after
// it; another jump hook at the entry is accepted when it leads to executable code. Nothing in
// D2RCore is read or checked, so a new D2RCore build (D2RLoader 1.4) needs no change here.

#include "game_sites.hpp"

#include <D2RLPlugin/api.h>

#include <array>
#include <cstdint>

namespace RuffnecKk::MapSense::Detail {

inline const std::uintptr_t& GameGetUnitStatRva = GameSites::Rva(GameSites::Table::GetUnitStat);
inline const std::uintptr_t& GameGetUnitAlignmentRva = GameSites::Rva(GameSites::Table::GetUnitAlignment);

class GameStatEntries final {
public:
    // Both must have been found (game_sites.cpp logs the one that was not).
    [[nodiscard]] auto Bind(const D2RL::PluginContext* context) noexcept -> bool {
        Reset();
        if (context == nullptr || context->exeBase == 0U) return false;
        if (!GameSites::Ready(GameSites::Table::Feature_unit_stats)) return false;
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
