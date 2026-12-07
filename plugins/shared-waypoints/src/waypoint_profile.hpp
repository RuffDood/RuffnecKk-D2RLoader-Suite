#pragma once

#include "waypoint_policy.hpp"

#include <D2RLPlugin/data_tables.h>
#include <nlohmann/json.hpp>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>

namespace shared_waypoints {

inline constexpr WaypointMask vanillaQuestGates = (WaypointMask{1} << 15)
    | (WaypointMask{1} << 16) | (WaypointMask{1} << 17) | (WaypointMask{1} << 26)
    | (WaypointMask{1} << 35) | (WaypointMask{1} << 38);
// Gated rows require proof from the game's quest state.
// Halls of Pain depends on the Anya portal even
// though its LevelDefs quest columns are zero.
inline constexpr WaypointMask vanillaEligible(WaypointMask nativeFlags) noexcept
{
    return reimaginedEligible(nativeFlags) & vanillaSlots & ~vanillaQuestGates;
}

inline constexpr std::size_t actInfoRowSize = 0x8C;
inline constexpr std::size_t actInfoWaypoints = 0x68;
inline constexpr std::size_t levelsRowSize = 0x18C;
inline constexpr std::size_t levelsAct = 0x0D;
inline constexpr std::size_t levelsWaypoint = 0xEC;
inline constexpr std::size_t levelDefsRowSize = 0x9C;
inline constexpr std::size_t levelDefsQuestFlag = 0;
inline constexpr std::size_t levelDefsQuestFlagEx = 4;
inline constexpr std::array<std::uint32_t, vanillaSlotCount> standardQuestFlags{
    0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 11, 11, 13,
    0, 0, 0, 0, 0, 0, 0, 0, 18,
    0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 39,
};

using WaypointMenu = std::array<std::array<int, 9>, 5>;

inline constexpr WaypointMenu vanillaMenu{{
    {0, 1, 2, 3, 4, 5, 6, 7, 8},
    {9, 10, 11, 12, 13, 14, 15, 16, 17},
    {18, 19, 20, 21, 22, 23, 24, 25, 26},
    {27, 28, 29, -1, -1, -1, -1, -1, -1},
    {30, 31, 32, 33, 34, 35, 36, 37, 38},
}};

inline constexpr auto reimaginedMenu = [] {
    auto menu = vanillaMenu;
    menu[3][3] = 39; // Moo Moo Farm is displayed in Act IV.
    menu[4] = {30, 31, 32, 33, 35, 36, 37, 38, 40};
    return menu;
}();

template <typename T>
T readField(const std::byte* row, std::size_t offset) noexcept
{
    T value{};
    std::memcpy(&value, row + offset, sizeof(value));
    return value;
}

inline bool verifyWaypointLayout(const D2RL::DataTables::TableView& menu,
                                 const D2RL::DataTables::TableView& levels,
                                 const D2RL::DataTables::TableView& levelDefs,
                                 std::span<const int> ids,
                                 const WaypointMenu& expectedMenu) noexcept
{
    if (!menu.rows || !levels.rows || !levelDefs.rows
        || menu.rowSize != actInfoRowSize || menu.rowCount != expectedMenu.size()
        || levels.rowSize != levelsRowSize || levelDefs.rowSize != levelDefsRowSize
        || levelDefs.rowCount != levels.rowCount
        || !menu.revision || menu.revision != levels.revision || levels.revision != levelDefs.revision) return false;

    const auto* const menuRows = static_cast<const std::byte*>(menu.rows);
    const auto* const levelRows = static_cast<const std::byte*>(levels.rows);
    const auto* const questRows = static_cast<const std::byte*>(levelDefs.rows);
    for (std::size_t slot = 0; slot < ids.size(); ++slot) {
        const auto level = static_cast<std::uint32_t>(ids[slot]);
        if (!level || level >= levels.rowCount) return false;
        const auto* const levelRow = levelRows + level * levelsRowSize;
        const auto* const questRow = questRows + level * levelDefsRowSize;
        const auto act = slot < 27 ? slot / 9 : slot < 30 ? 3u : slot == 39 ? 0u : 4u;
        const auto quest = slot < standardQuestFlags.size() ? standardQuestFlags[slot] : slot == 39 ? 26u : 0u;
        const auto expansionQuest = slot == 39 ? 40u : quest;
        if (readField<std::uint8_t>(levelRow, levelsAct) != act
            || readField<std::uint8_t>(levelRow, levelsWaypoint) != slot
            || readField<std::uint32_t>(questRow, levelDefsQuestFlag) != quest
            || readField<std::uint32_t>(questRow, levelDefsQuestFlagEx) != expansionQuest) return false;
    }

    for (std::size_t act = 0; act < expectedMenu.size(); ++act) {
        const auto* const menuRow = menuRows + act * actInfoRowSize;
        for (std::size_t entry = 0; entry < expectedMenu[act].size(); ++entry) {
            const auto slot = expectedMenu[act][entry];
            const auto level = readField<std::int32_t>(menuRow, actInfoWaypoints + entry * 4);
            if (level != (slot == -1 ? -1 : ids[slot])) return false;
        }
    }

    // Index zero is the native sentinel. Validate off-menu owners as well.
    for (std::uint32_t level = 1; level < levels.rowCount; ++level) {
        const auto* const row = levelRows + level * levelsRowSize;
        const auto waypoint = readField<std::uint8_t>(row, levelsWaypoint);
        if (waypoint == 255) continue;
        if (waypoint >= ids.size() || static_cast<std::uint32_t>(ids[waypoint]) != level) return false;
    }
    return true;
}

// D2R creates a save folder after plugins load, so the folder, and on a fresh
// install its parents, may not exist yet. Resolve whatever already exists and
// accept a missing folder; the ledger lock fails until D2R creates it.
inline std::filesystem::path resolveExistingPrefix(const std::filesystem::path& path)
{
    std::error_code error;
    auto resolved = std::filesystem::weakly_canonical(path, error);
    if (error) return {};
    const auto status = std::filesystem::status(resolved, error);
    if (error && status.type() != std::filesystem::file_type::not_found) return {};
    return status.type() == std::filesystem::file_type::not_found || std::filesystem::is_directory(status)
        ? resolved : std::filesystem::path{};
}

inline std::filesystem::path resolveSaveFolder(const std::filesystem::path& root,
                                               const std::filesystem::path& package)
{
    if (package.empty()) return resolveExistingPrefix(root);
    std::ifstream modinfo(package / L"modinfo.json", std::ios::binary);
    const auto document = nlohmann::json::parse(modinfo, nullptr, false);
    if (!document.is_object() || !document.contains("savepath") || !document["savepath"].is_string()) return {};
    auto name = document["savepath"].get<std::string>();
    if (!name.empty() && (name.back() == '/' || name.back() == '\\')) name.pop_back();
    if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\:*?\"<>|") != name.npos
        || name.find('\0') != name.npos || name.back() == '.' || name.back() == ' ') return {};
    const auto parent = resolveExistingPrefix(root / L"mods");
    if (parent.empty()) return {};
    const std::u8string utf8Name(name.begin(), name.end());
    const auto folder = resolveExistingPrefix(parent / std::filesystem::path(utf8Name));
    return !folder.empty() && folder.parent_path() == parent ? folder : std::filesystem::path{};
}

} // namespace shared_waypoints
