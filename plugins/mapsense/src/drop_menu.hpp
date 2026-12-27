#pragma once

// Drop Markers menu logic (#1173): the ticks of a row, the search, the All
// column and the column headers. Nothing here draws or touches the game, so the
// tests drive it with scripted rows and a DropsOptions.

#include "drop_markers.hpp"
#include "mapsense_config.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace RuffnecKk::MapSense {

enum class DropColumn : std::uint8_t {
    ChatLine,
    Popup,
    Pillar,
    Marker,
};

inline constexpr std::size_t DropColumnCount = 4U;

// A group of ticks: none on, some on, or all on.
enum class DropTick : std::uint8_t {
    None,
    Partial,
    All,
};

[[nodiscard]] inline auto IsDropTicked(
        const DropsOptions& drops,
        DropColumn column,
        std::string_view key) noexcept -> bool {
    switch (column) {
    case DropColumn::ChatLine: return IsDropChatLineEnabled(drops, key);
    case DropColumn::Popup: return IsDropPopupEnabled(drops, key);
    case DropColumn::Pillar: return IsDropPillarEnabled(drops, key);
    case DropColumn::Marker: return IsDropMarkerEnabled(drops, key);
    }
    return false;
}

inline void SetDropTicked(
        DropsOptions& drops,
        DropColumn column,
        std::string_view key,
        bool enabled) {
    switch (column) {
    case DropColumn::ChatLine: SetDropChatLine(drops, key, enabled); break;
    case DropColumn::Popup: SetDropPopup(drops, key, enabled); break;
    case DropColumn::Pillar: SetDropPillar(drops, key, enabled); break;
    case DropColumn::Marker: SetDropMarker(drops, key, enabled); break;
    }
}

namespace DropMenuDetail {

struct Count final {
    std::size_t on{};
    std::size_t total{};

    [[nodiscard]] constexpr auto State() const noexcept -> DropTick {
        if (total == 0U || on == 0U) return DropTick::None;
        return on == total ? DropTick::All : DropTick::Partial;
    }
};

[[nodiscard]] inline auto CountRow(
        const DropsOptions& drops,
        const DropRow& row,
        DropColumn column) noexcept -> Count {
    Count count;
    for (const auto& item : row.items) {
        ++count.total;
        if (IsDropTicked(drops, column, item.key)) ++count.on;
    }
    return count;
}

} // namespace DropMenuDetail

// The tick of one column of a row: a base row reads every item behind it.
[[nodiscard]] inline auto RowTick(
        const DropsOptions& drops,
        const DropRow& row,
        DropColumn column) noexcept -> DropTick {
    return DropMenuDetail::CountRow(drops, row, column).State();
}

// Ticking or unticking a row sets every item behind it, one stored tick each.
inline void SetRowTick(
        DropsOptions& drops,
        const DropRow& row,
        DropColumn column,
        bool enabled) {
    for (const auto& item : row.items) {
        SetDropTicked(drops, column, item.key, enabled);
    }
}

// Which columns the All tick covers: the Light Beams column is left out while
// it cannot work, so All never writes a tick the player cannot see.
struct DropColumns final {
    bool chatLine{true};
    bool popup{true};
    bool pillar{true};
    bool marker{true};

    [[nodiscard]] constexpr auto Has(DropColumn column) const noexcept -> bool {
        switch (column) {
        case DropColumn::ChatLine: return chatLine;
        case DropColumn::Popup: return popup;
        case DropColumn::Pillar: return pillar;
        case DropColumn::Marker: return marker;
        }
        return false;
    }
};

inline constexpr DropColumn AllDropColumns[DropColumnCount]{
    DropColumn::ChatLine, DropColumn::Popup, DropColumn::Pillar, DropColumn::Marker};

// All: on when every signal of the row is on, partly on when only some are.
[[nodiscard]] inline auto RowAllTick(
        const DropsOptions& drops,
        const DropRow& row,
        DropColumns columns = {}) noexcept -> DropTick {
    DropMenuDetail::Count total;
    for (const auto column : AllDropColumns) {
        if (!columns.Has(column)) continue;
        const auto count = DropMenuDetail::CountRow(drops, row, column);
        total.on += count.on;
        total.total += count.total;
    }
    return total.State();
}

inline void SetRowAll(
        DropsOptions& drops,
        const DropRow& row,
        bool enabled,
        DropColumns columns = {}) {
    for (const auto column : AllDropColumns) {
        if (columns.Has(column)) SetRowTick(drops, row, column, enabled);
    }
}

// The click on a tri-state box: unticked or partly ticked turns every tick on,
// fully ticked turns every tick off.
[[nodiscard]] constexpr auto DropTickTarget(DropTick state) noexcept -> bool {
    return state != DropTick::All;
}

// Search. Every word of `needle` must appear (case-insensitively, as ASCII) in
// the row's name, base, kind words, or in the name or set name of one of its
// items. An empty needle matches every row.
[[nodiscard]] inline auto DropRowMatches(
        const DropRow& row,
        std::string_view needle) -> bool {
    std::string haystack = DropMarkersDetail::Lower(row.name);
    const auto append = [&](std::string_view text) {
        haystack += '\n';
        haystack += DropMarkersDetail::Lower(text);
    };
    append(row.code);
    append(row.kindText);
    for (const auto& item : row.items) {
        append(item.name);
        append(item.detail);
    }
    std::size_t position = 0;
    while (position < needle.size()) {
        while (position < needle.size()
               && (needle[position] == ' ' || needle[position] == '\t')) {
            ++position;
        }
        auto end = position;
        while (end < needle.size() && needle[end] != ' ' && needle[end] != '\t') {
            ++end;
        }
        if (end > position) {
            const auto word = DropMarkersDetail::Lower(
                needle.substr(position, end - position));
            if (haystack.find(word) == std::string::npos) return false;
        }
        position = end;
    }
    return true;
}

// The indices of the rows the search shows, in row order.
[[nodiscard]] inline auto FilterDropRows(
        std::span<const DropRow> rows,
        std::string_view needle) -> std::vector<std::size_t> {
    std::vector<std::size_t> shown;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        if (DropRowMatches(rows[index], needle)) shown.push_back(index);
    }
    return shown;
}

// Column headers act on exactly the rows `shown` lists.
[[nodiscard]] inline auto ColumnTick(
        const DropsOptions& drops,
        std::span<const DropRow> rows,
        const std::vector<std::size_t>& shown,
        DropColumn column) noexcept -> DropTick {
    DropMenuDetail::Count total;
    for (const auto index : shown) {
        const auto count = DropMenuDetail::CountRow(drops, rows[index], column);
        total.on += count.on;
        total.total += count.total;
    }
    return total.State();
}

inline void SetColumnTick(
        DropsOptions& drops,
        std::span<const DropRow> rows,
        const std::vector<std::size_t>& shown,
        DropColumn column,
        bool enabled) {
    for (const auto index : shown) {
        SetRowTick(drops, rows[index], column, enabled);
    }
}

[[nodiscard]] inline auto AllColumnTick(
        const DropsOptions& drops,
        std::span<const DropRow> rows,
        const std::vector<std::size_t>& shown,
        DropColumns columns = {}) noexcept -> DropTick {
    DropMenuDetail::Count total;
    for (const auto index : shown) {
        for (const auto column : AllDropColumns) {
            if (!columns.Has(column)) continue;
            const auto count =
                DropMenuDetail::CountRow(drops, rows[index], column);
            total.on += count.on;
            total.total += count.total;
        }
    }
    return total.State();
}

inline void SetAllColumn(
        DropsOptions& drops,
        std::span<const DropRow> rows,
        const std::vector<std::size_t>& shown,
        bool enabled,
        DropColumns columns = {}) {
    for (const auto index : shown) SetRowAll(drops, rows[index], enabled, columns);
}

} // namespace RuffnecKk::MapSense
