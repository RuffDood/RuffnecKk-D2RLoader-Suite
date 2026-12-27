// The rules with no game in them: the command a Ctrl + click sends, the refund message, and how many ranks a refund takes.
#pragma once

#include "settings.hpp"

#include <algorithm>
#include <cstddef>
#include <span>

namespace RuffnecKk::BulkSkill {

// D2R's allocate-skill command: the opcode, the skill ID and the points after the first (0xFFFF: all), little-endian.
constexpr std::uint8_t AllocateSkillOpcode = 0x3B;
constexpr std::size_t CommandSize = 5;
using Command = std::array<std::uint8_t, CommandSize>;

// Ctrl wins over Shift. nullopt: not an allocate-skill command, so it goes out unchanged.
constexpr auto CtrlCommand(const std::uint8_t* bytes, std::size_t size, int points) noexcept -> std::optional<Command> {
    if (bytes == nullptr || size != CommandSize || bytes[0] != AllocateSkillOpcode) return std::nullopt;
    const auto extra = static_cast<std::uint32_t>(std::clamp(points, 1, 1000) - 1);
    return Command{bytes[0], bytes[1], bytes[2], static_cast<std::uint8_t>(extra), static_cast<std::uint8_t>(extra >> 8)};
}

// Where the skill tree shows a skill, as SkillDesc.txt has it: SkillPage, SkillColumn and SkillRow, all from 1.
struct Position {
    std::uint8_t page;
    std::uint8_t column;
    std::uint8_t row;
    bool operator==(const Position&) const = default;
};

// The skill tree's icons are named "SkillButton<page> <column>,<row>", with column and row from 0, inside their tab:
// "Tab0/SkillButtonContainer/SkillButton3 1,0".
constexpr auto ParseIcon(std::string_view path) noexcept -> std::optional<Position> {
    constexpr std::string_view Prefix = "SkillButton";
    auto name = path.substr(path.rfind('/') + 1);  // npos + 1 is 0: the whole path
    if (!name.starts_with(Prefix)) return std::nullopt;
    name.remove_prefix(Prefix.size());
    std::array<unsigned, 3> numbers{};
    constexpr std::array<char, 3> Ends{' ', ',', '\0'};
    for (std::size_t index = 0; index < numbers.size(); ++index) {
        std::size_t digits = 0;
        for (; digits < name.size() && name[digits] >= '0' && name[digits] <= '9' && digits < 3; ++digits) {
            numbers[index] = numbers[index] * 10 + static_cast<unsigned>(name[digits] - '0');
        }
        if (digits == 0) return std::nullopt;
        name.remove_prefix(digits);
        if (Ends[index] == '\0') {
            if (!name.empty()) return std::nullopt;
        } else {
            if (name.empty() || name.front() != Ends[index]) return std::nullopt;
            name.remove_prefix(1);
        }
    }
    if (numbers[0] > 255 || numbers[1] > 254 || numbers[2] > 254) return std::nullopt;
    return Position{static_cast<std::uint8_t>(numbers[0]), static_cast<std::uint8_t>(numbers[1] + 1), static_cast<std::uint8_t>(numbers[2] + 1)};
}

// The message names the icon, not the skill: the host looks the skill up in its own tables.
struct RefundRequest {
    Position icon;
    Action action;
    bool operator==(const RefundRequest&) const = default;
};
using RefundMessage = std::array<std::uint8_t, 4>;

constexpr auto Encode(RefundRequest request) noexcept -> RefundMessage {
    return {request.icon.page, request.icon.column, request.icon.row, static_cast<std::uint8_t>(request.action)};
}

// The message comes from another player's machine: anything but the exact form is refused.
constexpr auto Decode(const std::uint8_t* bytes, std::size_t size) noexcept -> std::optional<RefundRequest> {
    if (bytes == nullptr || size != std::tuple_size_v<RefundMessage> || bytes[3] > static_cast<std::uint8_t>(Action::All)) return std::nullopt;
    return RefundRequest{{bytes[0], bytes[1], bytes[2]}, static_cast<Action>(bytes[3])};
}

// A learned skill of the player: its base rank and the skills it needs (-1: none).
struct Learned {
    int id;
    int rank;
    std::array<int, 3> needs{-1, -1, -1};
};

// The ranks a refund takes from `skill`, 0 for none. The last rank stays while another learned skill needs it.
constexpr auto RanksToRemove(std::span<const Learned> learned, int skill, Action action, int batchPoints) noexcept -> int {
    int rank = 0;
    int keep = 0;
    for (const auto& entry : learned) {
        if (entry.id == skill) rank = entry.rank;
        else if (entry.rank > 0 && std::ranges::find(entry.needs, skill) != entry.needs.end()) keep = 1;
    }
    const int wanted = action == Action::Single ? 1 : action == Action::Batch ? batchPoints : rank;
    return std::max(0, std::min(wanted, rank - keep));
}

}  // namespace RuffnecKk::BulkSkill
