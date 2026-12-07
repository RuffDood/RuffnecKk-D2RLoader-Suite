#include "waypoint_policy.hpp"

using namespace shared_waypoints;

constexpr WaypointMask coldPlains = WaypointMask{1} << 1;
constexpr WaypointMask catacombs = WaypointMask{1} << 8;
constexpr WaypointMask lutGholein = WaypointMask{1} << 9;
constexpr WaypointMask cowLevel = WaypointMask{1} << 39;
constexpr WaypointMask labyrinth = WaypointMask{1} << 40;
constexpr WaypointMask unsupported = WaypointMask{1} << 41;
constexpr WaypointMask actOne = (WaypointMask{1} << 9) - 1;

constexpr bool sharesAndRespectsEligibility()
{
    WaypointLedger profile;
    constexpr auto paladin = coldPlains | lutGholein | cowLevel | labyrinth | unsupported;
    if (profile.merge(CharacterMode::softcore, Difficulty::normal, paladin, actOne) != paladin) {
        return false;
    }

    return profile.merge(CharacterMode::softcore, Difficulty::normal, catacombs, actOne)
               == (coldPlains | catacombs)
        && profile.merge(CharacterMode::softcore, Difficulty::normal, 0, actOne | lutGholein)
               == (coldPlains | catacombs | lutGholein)
        && profile.merge(CharacterMode::softcore, Difficulty::normal, 0, ~WaypointMask{0})
               == (coldPlains | catacombs | lutGholein | cowLevel | labyrinth);
}

constexpr bool isolatesPools()
{
    WaypointLedger profile;
    WaypointLedger otherProfile;
    profile.merge(CharacterMode::softcore, Difficulty::normal, coldPlains, actOne);

    return profile.merge(CharacterMode::hardcore, Difficulty::normal, 0, actOne) == 0
        && profile.merge(CharacterMode::softcore, Difficulty::nightmare, 0, actOne) == 0
        && profile.merge(CharacterMode::softcore, Difficulty::hell, 0, actOne) == 0
        && otherProfile.merge(CharacterMode::softcore, Difficulty::normal, 0, actOne) == 0
        && !profile.merge(static_cast<CharacterMode>(2), Difficulty::normal, 0, actOne)
        && !profile.merge(CharacterMode::softcore, static_cast<Difficulty>(3), 0, actOne);
}

static_assert(sharesAndRespectsEligibility());
static_assert(isolatesPools());
static_assert(reimaginedEligible(1) == actOne);
static_assert(reimaginedEligible(lutGholein) == (WaypointMask{1} << 18) - 1);
static_assert(reimaginedEligible(WaypointMask{1} << 30) == actOne);
static_assert(reimaginedEligible(lutGholein | (WaypointMask{1} << 18) | (WaypointMask{1} << 27))
              == (((WaypointMask{1} << 30) - 1) | cowLevel));
static_assert(reimaginedEligible(lutGholein | (WaypointMask{1} << 18) | (WaypointMask{1} << 27)
                                 | (WaypointMask{1} << 30)) == reimaginedSlots);

// D2R keeps the dead bit on a Softcore character after any death; only a dead
// Hardcore character is out of play.
static_assert(sharesWaypoints(0));
static_assert(sharesWaypoints(deadStatus));
static_assert(sharesWaypoints(hardcoreStatus));
static_assert(!sharesWaypoints(hardcoreStatus | deadStatus));
static_assert(sharesWaypoints(0x0F08));
