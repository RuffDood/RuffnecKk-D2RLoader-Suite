#pragma once

#include "waypoint_policy.hpp"
#include <filesystem>
#include <string>

namespace shared_waypoints {

// File name of the ledger this build uses for the layout, or empty when this build keeps none for it.
// Same source as mergePersistent, so check lines name the file that is really written.
std::string ledgerFileName(WaypointLayout layout);

// The caller resolves an isolated profile directory and verifies its mapping.
// Failure leaves the recipient's native flags alone. A later click can retry.
std::optional<WaypointMask> mergePersistent(
    const std::filesystem::path& profileDirectory, WaypointLayout layout, CharacterMode mode,
    Difficulty difficulty, WaypointMask discoveries, WaypointMask eligible,
    WaypointMask* ledgerPool = nullptr);

} // namespace shared_waypoints
