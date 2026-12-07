#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace shared_waypoints {

using WaypointMask = std::uint64_t;
constexpr auto vanillaSlotCount = 39u;
constexpr WaypointMask vanillaSlots = (WaypointMask{1} << vanillaSlotCount) - 1;
constexpr WaypointMask reimaginedSlots = (WaypointMask{1} << 41) - 1;
// Withhold quest-gated travel until recipient eligibility can be proven.
// Ice Cave 2 is off-menu, and the Labyrinth entrance prerequisite is unverified.
constexpr WaypointMask reimaginedUnverifiedInheritance = (WaypointMask{1} << 15)
    | (WaypointMask{1} << 16) | (WaypointMask{1} << 17) | (WaypointMask{1} << 26)
    | (WaypointMask{1} << 34) | (WaypointMask{1} << 35) | (WaypointMask{1} << 38)
    | (WaypointMask{1} << 39) | (WaypointMask{1} << 40);

constexpr WaypointMask reimaginedEligible(WaypointMask nativeFlags) noexcept
{
    constexpr auto lutGholein = WaypointMask{1} << 9;
    constexpr auto kurastDocks = WaypointMask{1} << 18;
    constexpr auto fortress = WaypointMask{1} << 27;
    constexpr auto harrogath = WaypointMask{1} << 30;
    constexpr auto cowLevel = WaypointMask{1} << 39;

    // Town waypoints are native progression markers. They cannot be inherited
    // until they are already set, so sharing cannot establish act access.
    if (!(nativeFlags & lutGholein)) return lutGholein - 1;
    if (!(nativeFlags & kurastDocks)) return kurastDocks - 1;
    if (!(nativeFlags & fortress)) return fortress - 1;
    // Reimagined lists the Cow Level in Act IV and the Labyrinth in Act V.
    if (!(nativeFlags & harrogath)) return (harrogath - 1) | cowLevel;
    return reimaginedSlots;
}

enum class CharacterMode : std::uint8_t { softcore, hardcore };

inline constexpr std::uint16_t hardcoreStatus = 0x04;
inline constexpr std::uint16_t deadStatus = 0x08;

// D2R keeps the dead bit on a Softcore character after any death, and that
// character stays playable. Only a dead Hardcore character is out of play.
constexpr bool sharesWaypoints(std::uint16_t status) noexcept
{
    constexpr auto deadHardcore = hardcoreStatus | deadStatus;
    return (status & deadHardcore) != deadHardcore;
}
enum class Difficulty : std::uint8_t { normal, nightmare, hell };
enum class WaypointLayout { vanilla, reimagined };

// One ledger belongs to one resolved mod save profile and waypoint mapping.
class WaypointLedger {
public:
    using Pools = std::array<std::array<WaypointMask, 3>, 2>;

    constexpr WaypointLedger() = default;
    constexpr explicit WaypointLedger(Pools pools) noexcept : pools_(pools) {}
    constexpr const Pools& pools() const noexcept { return pools_; }

    // Supply saved discoveries for the active difficulty and an independently
    // verified eligibility mask for the recipient. Refusal leaves the ledger intact.
    constexpr std::optional<WaypointMask> merge(
        CharacterMode mode, Difficulty difficulty, WaypointMask discoveries,
        WaypointMask eligible) noexcept
    {
        const auto modeIndex = static_cast<std::size_t>(mode);
        const auto difficultyIndex = static_cast<std::size_t>(difficulty);
        if (modeIndex >= pools_.size() || difficultyIndex >= pools_.front().size()) {
            return std::nullopt;
        }

        auto& pool = pools_[modeIndex][difficultyIndex];
        pool |= discoveries & reimaginedSlots;
        return discoveries | (pool & eligible & reimaginedSlots);
    }

private:
    Pools pools_{};
};

} // namespace shared_waypoints
