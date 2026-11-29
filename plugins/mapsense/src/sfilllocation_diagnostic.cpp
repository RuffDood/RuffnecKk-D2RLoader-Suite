#include "sfilllocation_diagnostic.hpp"
#include "game_sites.hpp"

#include <D2RLPlugin/api.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace RuffnecKk::MapSense {
namespace {

// The guard (movsxd index; load the signed lookup entry; branch to the shared diagnostic tail
// only when that entry is negative), the first tail (diagnostic arguments; logger CALL; the jump
// that skips the fill after the first negative-index path) and the second branch (test ecx,ecx;
// non-negative branch; diagnostic arguments; logger CALL; the jump that skips the fill after the
// second path) are found by their bytes (game_patterns.h, feature "sfilllocation"). The two
// logger CALLs are at fixed offsets in the tail and the branch.
const std::uintptr_t& FirstNegativeIndexTailWitnessRva = GameSites::Rva(GameSites::Table::FirstNegativeIndexTailWitness);
const std::uintptr_t& SecondNegativeIndexBranchWitnessRva = GameSites::Rva(GameSites::Table::SecondNegativeIndexBranchWitness);
constexpr std::size_t FirstNegativeIndexDiagnosticCallOffset = 11U;
constexpr std::size_t SecondNegativeIndexDiagnosticCallOffset = 17U;

// The logger CALLs in the reference image; the call distance is taken from the game image
// (it changes when the code moves).
constexpr std::array<std::uint8_t, 5U>
    FirstNegativeIndexDiagnosticCallExpected{
        0xE8, 0x5C, 0xFE, 0x63, 0x00,
    };
constexpr std::array<std::uint8_t, 5U>
    SecondNegativeIndexDiagnosticCallExpected{
    0xE8, 0x60, 0xFC, 0x63, 0x00,
};

bool Installed{};

} // namespace

auto ValidateSFillLocationDiagnosticSuppression(
        const D2RL::PluginContext* context) noexcept -> bool {
    if (!D2RL::HasContext(context) || context->exeBase == 0) return false;
    if (GameSites::Ready(GameSites::Table::Feature_sfilllocation)) {
        return true;
    }
    context->LogError(
        "MapSense: an sFillLocation diagnostic branch fingerprint mismatched or collided; plugin refused before installing native hooks.");
    return false;
}

auto InstallSFillLocationDiagnosticSuppression(
        const D2RL::PluginContext* context) noexcept -> bool {
    if (Installed) return true;
    if (!D2RL::HasContext(context) || context->exeBase == 0) return false;
    std::array<std::uint8_t, 5U> firstCall{};
    std::array<std::uint8_t, 5U> secondCall{};
    if (!GameSites::ExpectedBytes(GameSites::Table::FirstNegativeIndexTailWitness,
            FirstNegativeIndexDiagnosticCallOffset, FirstNegativeIndexDiagnosticCallExpected, firstCall)
        || !GameSites::ExpectedBytes(GameSites::Table::SecondNegativeIndexBranchWitness,
            SecondNegativeIndexDiagnosticCallOffset, SecondNegativeIndexDiagnosticCallExpected, secondCall)
        || !context->PatchNop(
            FirstNegativeIndexTailWitnessRva + FirstNegativeIndexDiagnosticCallOffset,
            firstCall.data(),
            static_cast<std::uint32_t>(firstCall.size()),
            static_cast<std::uint32_t>(firstCall.size()))
        || !context->PatchNop(
            SecondNegativeIndexBranchWitnessRva + SecondNegativeIndexDiagnosticCallOffset,
            secondCall.data(),
            static_cast<std::uint32_t>(secondCall.size()),
            static_cast<std::uint32_t>(secondCall.size()))) {
        context->LogError(
            "MapSense: a tracked sFillLocation diagnostic suppression was refused; plugin remains inactive.");
        return false;
    }
    Installed = true;
    context->LogInfo(
        "MapSense: both tracked sFillLocation negative-index diagnostic suppressions installed.");
    return true;
}

void ShutdownSFillLocationDiagnosticSuppression() noexcept {
    Installed = false;
    // D2RLoader restores this registered patch after the plugin unload callback.
}

} // namespace RuffnecKk::MapSense
