#pragma once

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/diagnostics.h>
#include <RuffnecKk/tracked_native_transform.hpp>

#include "game_function_entry.hpp"
#include "game_sites.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace RuffnecKk::MapSense::Detail {

// Known place in the reference image; MapSense finds it by its bytes (game_patterns.h:
// ClientUnitHashLookup) and uses where it was found.
inline constexpr std::uintptr_t ClientUnitHashLookupRva = 0x09F270;
inline constexpr std::size_t ClientUnitHashLookupDisplacedBytes = 7U;

// The client unit lookup at 0x09F270 is a game function that MapSense reaches through
// GetUnitByIdAndType. D2RLoader puts a detour of its own at its entry (`jmp guard; nop; nop`, the
// guard rejects unit id -1), at a different place on 1.3.1 and 1.4, and other plugins may hook it
// too. As for any game function MapSense only calls (game_function_entry.hpp), the 7-byte entry is
// the original bytes or a jump to executable code; everything after it must be the game's code.

[[nodiscard]] constexpr auto ModificationKindName(D2RL::Diagnostics::ModificationKind kind) noexcept
        -> const char* {
    switch (kind) {
    case D2RL::Diagnostics::ModificationKind::BytePatch: return "byte patch";
    case D2RL::Diagnostics::ModificationKind::InlineHook: return "inline hook";
    case D2RL::Diagnostics::ModificationKind::Multiple: return "several";
    case D2RL::Diagnostics::ModificationKind::SiteHook: return "site hook";
    case D2RL::Diagnostics::ModificationKind::LoaderPatch: return "loader patch";
    case D2RL::Diagnostics::ModificationKind::LoaderReplacement: return "loader replacement";
    case D2RL::Diagnostics::ModificationKind::Unknown: break;
    }
    return "unknown";
}

// One information line naming who modified the lookup's entry, where the loader can say.
// Purely informative: nothing depends on it.
template <std::size_t Size>
inline void LogClientUnitHashLookupOwner(
        const D2RL::PluginContext* context,
        const std::array<std::uint8_t, Size>& original) noexcept {
    const D2RL::DiagnosticsService* diagnostics{};
    if (context->QueryService(&diagnostics) != D2RL::ServiceQueryResult::Success
        || !D2RL::HasDiagnosticsServiceField(
            diagnostics, D2RL::DiagnosticsServiceEnumerateModificationRangesFieldEnd)
        || diagnostics->enumerateModificationRanges == nullptr) {
        context->LogInfo(
            "MapSense: client unit lookup 0x09F270 has a jump at its entry (owner not reported by this D2RLoader); accepted.");
        return;
    }
    const D2RL::Diagnostics::HookQuery query{
        .structSize = D2RL::Diagnostics::HookQuerySize,
        .flags = 0U,
        .rva = GameSites::Rva(GameSites::Table::ClientUnitHashLookup),
        .expected = original.data(),
        .expectedSize = static_cast<std::uint32_t>(ClientUnitHashLookupDisplacedBytes),
        .reserved = 0U,
    };
    std::array<D2RL::Diagnostics::ModificationRange, 4U> ranges{};
    for (auto& range : ranges) range.structSize = sizeof(D2RL::Diagnostics::ModificationRange);
    std::uint32_t count{};
    const auto result = diagnostics->enumerateModificationRanges(
        context, &query, ranges.data(), static_cast<std::uint32_t>(ranges.size()), &count);
    if ((result != D2RL::Diagnostics::Result::Success
            && result != D2RL::Diagnostics::Result::BufferTooSmall)
        || count == 0U) {
        context->LogInfo(
            "MapSense: client unit lookup 0x09F270 has a jump at its entry (no modification range reported); accepted.");
        return;
    }
    for (std::uint32_t index = 0U; index < count && index < ranges.size(); ++index) {
        const auto& range = ranges[index];
        const auto ownerEnd = std::find(std::begin(range.ownerPluginId),
            std::end(range.ownerPluginId), '\0');
        const std::string_view owner{range.ownerPluginId,
            static_cast<std::size_t>(ownerEnd - std::begin(range.ownerPluginId))};
        char message[256]{};
        std::snprintf(message, sizeof(message),
            "MapSense: client unit lookup 0x09F270 entry: %s, %s at +0x%llX (%u bytes), owner %.*s, call-through %s; accepted.",
            range.state == D2RL::Diagnostics::ModificationState::Tracked ? "tracked"
                : range.state == D2RL::Diagnostics::ModificationState::Untracked ? "untracked"
                : range.state == D2RL::Diagnostics::ModificationState::ReplacedByLoader ? "replaced by the loader"
                : range.state == D2RL::Diagnostics::ModificationState::ChangedByLoader ? "changed by the loader"
                : "unchanged",
            ModificationKindName(range.kind),
            static_cast<unsigned long long>(range.rva),
            range.size,
            owner.empty() ? 9 : static_cast<int>(owner.size()),
            owner.empty() ? "D2RLoader" : owner.data(),
            range.callThrough == D2RL::Diagnostics::CallThroughState::Yes ? "yes"
                : range.callThrough == D2RL::Diagnostics::CallThroughState::No ? "no" : "unknown");
        context->LogInfo(message);
    }
}

template <std::size_t Size>
[[nodiscard]] inline auto ValidateClientUnitHashLookup(
        const D2RL::PluginContext* context,
        const std::array<std::uint8_t, Size>& expected,
        bool independentUnitLayoutWitnessesMatch) noexcept -> bool {
    static_assert(Size > ClientUnitHashLookupDisplacedBytes);
    if (!independentUnitLayoutWitnessesMatch) return false;
    // Found by its bytes at load (game_sites.cpp); a jump hook at the entry (the loader's own
    // detour, or another plugin's) is accepted there when it leads to executable code.
    if (!GameSites::Found(GameSites::Table::ClientUnitHashLookup)) return false;
    static std::atomic_bool ownerLogged{};
    if (GameSites::Hooked(GameSites::Table::ClientUnitHashLookup)
        && !ownerLogged.exchange(true, std::memory_order_acq_rel)) {
        LogClientUnitHashLookupOwner(context, expected);
    }
    return true;
}

} // namespace RuffnecKk::MapSense::Detail
