#pragma once

// Drop Markers (#1170): the data and policy half of the rune chat line. Nothing
// here touches the game, so the tests drive it with scripted tables and
// sightings. The native observer is drop_markers_native.cpp.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace RuffnecKk::MapSense {

// What a menu row stands for (#1173). Runes and other misc items are one row
// per table row; uniques and sets are one row per rarity and base item.
enum class DropRowKind : std::uint8_t {
    Rune,
    Misc,
    UniqueBase,
    SetBase,
};

// One specific item behind a row. `key` is the settings key its ticks are
// stored under: the item code for a rune or misc item, "u:<index>" for a
// unique and "s:<index>" for a set item. `fileIndex` is the row number the
// client stores in the item's data (the position among the table's rows, the
// "Expansion" separator not counted).
struct DropItem final {
    std::string key{};
    std::string nameKey{};
    std::string name{};
    std::string detailKey{};
    std::string detail{};
    std::uint32_t fileIndex{};
};

// One row of the Drop Markers list. `classId` is the item base index the
// client stores in an item unit: weapons, then armor, then misc rows, in table
// order, the "Expansion" separator row not counted. For a base row `code`,
// `nameKey`, `name` and `classId` are the base item's.
struct DropRow final {
    std::string code{};
    std::string nameKey{};
    std::string name{};
    std::uint32_t classId{};
    DropRowKind kind{DropRowKind::Rune};
    // Lower-case words the search matches as the item's kind ("ring", "key").
    std::string kindText{};
    std::vector<DropItem> items{};
    // A row unfolded from a unique or set base row (#1174): it stands for one
    // specific item, `name` is that item's name and `code` its base's.
    bool specific{};
};

using DropRuneRow = DropRow;

// A row's own identity in the menu: the item code for a rune or misc item, the
// base code behind a rarity prefix for a base row.
[[nodiscard]] inline auto DropRowId(const DropRow& row) -> std::string {
    if (row.specific && !row.items.empty()) return row.items.front().key;
    switch (row.kind) {
    case DropRowKind::UniqueBase: return "u/" + row.code;
    case DropRowKind::SetBase: return "s/" + row.code;
    default: return row.code;
    }
}

namespace DropMarkersDetail {

[[nodiscard]] inline auto SplitTabs(std::string_view line)
        -> std::vector<std::string_view> {
    std::vector<std::string_view> cells;
    std::size_t start = 0;
    for (;;) {
        const auto tab = line.find('\t', start);
        if (tab == std::string_view::npos) {
            cells.push_back(line.substr(start));
            return cells;
        }
        cells.push_back(line.substr(start, tab - start));
        start = tab + 1U;
    }
}

[[nodiscard]] inline auto SplitLines(std::string_view text)
        -> std::vector<std::string_view> {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        auto line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1U);
        if (end != text.size() || !line.empty()) lines.push_back(line);
        start = end + 1U;
    }
    return lines;
}

struct ItemTableRow final {
    std::string_view name{};
    std::string_view code{};
    std::string_view type{};
    std::string_view nameKey{};
};

// Reads the item rows of one TXT table. A missing `name` or `code` column
// fails the table; `type` and `namestr` are optional (weapons and armor lack
// no column the rune path needs). The Expansion separator is dropped here.
[[nodiscard]] inline auto ReadItemTable(
        std::string_view text,
        std::vector<ItemTableRow>& rows) -> bool {
    const auto lines = SplitLines(text);
    if (lines.empty()) return false;
    const auto header = SplitTabs(lines.front());
    const auto column = [&](std::string_view wanted) -> std::optional<std::size_t> {
        for (std::size_t index = 0; index < header.size(); ++index) {
            if (header[index] == wanted) return index;
        }
        return std::nullopt;
    };
    const auto name = column("name");
    const auto code = column("code");
    if (!name || !code) return false;
    const auto type = column("type");
    const auto nameKey = column("namestr");
    for (std::size_t index = 1U; index < lines.size(); ++index) {
        const auto cells = SplitTabs(lines[index]);
        const auto cell = [&](std::optional<std::size_t> position) {
            return position && *position < cells.size()
                ? cells[*position] : std::string_view{};
        };
        if (cell(name) == "Expansion") continue;
        rows.push_back({cell(name), cell(code), cell(type), cell(nameKey)});
    }
    return true;
}

} // namespace DropMarkersDetail

// Lists every rune row (`type` = rune) of the active misc table, with the
// class id the client uses for it. Returns nullopt when a table cannot be read.
[[nodiscard]] inline auto ParseDropRunes(
        std::string_view weapons,
        std::string_view armor,
        std::string_view misc) -> std::optional<std::vector<DropRow>> {
    std::vector<DropMarkersDetail::ItemTableRow> weaponRows;
    std::vector<DropMarkersDetail::ItemTableRow> armorRows;
    std::vector<DropMarkersDetail::ItemTableRow> miscRows;
    if (!DropMarkersDetail::ReadItemTable(weapons, weaponRows)
        || !DropMarkersDetail::ReadItemTable(armor, armorRows)
        || !DropMarkersDetail::ReadItemTable(misc, miscRows)) {
        return std::nullopt;
    }
    const auto base = static_cast<std::uint32_t>(
        weaponRows.size() + armorRows.size());
    std::vector<DropRow> runes;
    for (std::size_t index = 0; index < miscRows.size(); ++index) {
        const auto& row = miscRows[index];
        if (row.type != "rune" || row.code.empty() || row.code.size() > 4U) {
            continue;
        }
        DropRow rune{
            std::string(row.code),
            std::string(row.nameKey.empty() ? row.code : row.nameKey),
            std::string(row.name),
            base + static_cast<std::uint32_t>(index),
        };
        rune.items.push_back({rune.code, rune.nameKey, rune.name, {}, {}, 0U});
        runes.push_back(std::move(rune));
    }
    return runes;
}

// The item tables a catalogue is built from. The three item tables are
// required; the rest are optional, and a missing one only loses what it adds
// (kind words, unique and set rows).
struct DropTables final {
    std::string_view weapons{};
    std::string_view armor{};
    std::string_view misc{};
    std::string_view itemTypes{};
    std::string_view uniqueItems{};
    std::string_view setItems{};
    std::string_view sets{};
};

namespace DropMarkersDetail {

[[nodiscard]] inline auto Lower(std::string_view text) -> std::string {
    std::string lowered(text);
    for (auto& character : lowered) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    return lowered;
}

[[nodiscard]] inline auto Trim(std::string_view text) -> std::string_view {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1U);
    }
    return text;
}

// A game string as plain text. pd2rX's item names carry D2 colour codes ("\xC3\xBF" "c8", which D2R's
// string service returns as U+E07E and the colour character), icon glyphs of
// the game font (U+E000 to U+F8FF), line breaks, padding and grammar tags such as "[fs]"; none of them
// draws in the pop-up's font or in the chat line. Empty when nothing readable is left.
[[nodiscard]] inline auto PlainItemName(std::string_view text) -> std::string {
    std::string plain;
    bool space = false;
    for (std::size_t index = 0U; index < text.size();) {
        const auto rest = text.substr(index);
        const auto byte = static_cast<unsigned char>(rest.front());
        if ((rest.starts_with("\xC3\xBF" "c") || rest.starts_with("\xEE\x81\xBE"))
                && rest.size() >= 4U) {
            index += 4U;
        } else if (rest.size() >= 3U
                && ((byte == 0xEEU)
                    || (byte == 0xEFU && static_cast<unsigned char>(rest[1]) < 0xA4U))) {
            index += 3U;
        } else if (byte == '[' && plain.empty() && rest.find(']') != std::string_view::npos
                && rest.find(']') <= 3U) {
            index += rest.find(']') + 1U;
        } else if (byte <= ' ') {
            space = !plain.empty();
            ++index;
        } else {
            if (space) plain.push_back(' ');
            space = false;
            plain.push_back(rest.front());
            ++index;
        }
    }
    return plain;
}

// A TSV table with case-insensitive column names.
struct Table final {
    std::vector<std::string_view> header{};
    std::vector<std::vector<std::string_view>> rows{};

    [[nodiscard]] auto Column(std::string_view wanted) const
            -> std::optional<std::size_t> {
        const auto lowered = Lower(wanted);
        for (std::size_t index = 0; index < header.size(); ++index) {
            if (Lower(Trim(header[index])) == lowered) return index;
        }
        return std::nullopt;
    }

    [[nodiscard]] static auto Cell(
            const std::vector<std::string_view>& row,
            std::optional<std::size_t> column) -> std::string_view {
        return column && *column < row.size()
            ? Trim(row[*column]) : std::string_view{};
    }
};

[[nodiscard]] inline auto ReadTable(std::string_view text) -> Table {
    Table table;
    const auto lines = SplitLines(text);
    if (lines.empty()) return table;
    table.header = SplitTabs(lines.front());
    for (std::size_t index = 1U; index < lines.size(); ++index) {
        table.rows.push_back(SplitTabs(lines[index]));
    }
    return table;
}

// A key is stored as a TOML key between double quotes, so it cannot hold a
// quote, a backslash or a control character.
[[nodiscard]] inline auto IsStorableKeyText(std::string_view text) noexcept
        -> bool {
    if (text.empty() || text.size() > 80U) return false;
    for (const auto character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 0x20U || byte == 0x7FU || character == '"'
            || character == '\\') {
            return false;
        }
    }
    return true;
}

[[nodiscard]] inline auto IsItemCode(std::string_view code) noexcept -> bool {
    if (code.empty() || code.size() > 4U) return false;
    for (const auto character : code) {
        const auto alnum = (character >= '0' && character <= '9')
            || (character >= 'a' && character <= 'z')
            || (character >= 'A' && character <= 'Z');
        if (!alnum) return false;
    }
    return true;
}

struct BaseItem final {
    std::string name{};
    std::string nameKey{};
    std::string type{};
    std::uint32_t classId{};
};

} // namespace DropMarkersDetail

// Where an item table was found.
enum class DropTableSource : std::uint8_t {
    Missing,
    Mod,
    Vanilla,
    // The mod replaces the table with a BIN and ships no TXT for it, so the
    // vanilla TXT would describe other items.
    ModBinaryOnly,
};

// Reads one item table (`name` without extension): the active mod's TXT first,
// then the one in the mod's `base` folders, then the vanilla one, as the game
// does for a table the mod leaves alone. A BIN without TXT in either mod place
// ends the search.
[[nodiscard]] inline auto ReadDropTable(
        std::span<const std::filesystem::path> modDirectories,
        std::span<const std::filesystem::path> vanillaDirectories,
        const std::string& name,
        std::string& text) -> DropTableSource {
    const auto read = [&](std::span<const std::filesystem::path> directories) {
        for (const auto& directory : directories) {
            std::ifstream stream(directory / (name + ".txt"), std::ios::binary);
            if (!stream) continue;
            text.assign(std::istreambuf_iterator<char>(stream),
                        std::istreambuf_iterator<char>());
            return true;
        }
        return false;
    };
    const auto hasBinary = [&](
            std::span<const std::filesystem::path> directories) {
        for (const auto& directory : directories) {
            std::error_code error;
            if (std::filesystem::exists(directory / (name + ".bin"), error)) {
                return true;
            }
        }
        return false;
    };
    text.clear();
    std::vector<std::filesystem::path> modBaseDirectories;
    for (const auto& directory : modDirectories) {
        modBaseDirectories.push_back(directory / "base");
    }
    if (read(modDirectories)) return DropTableSource::Mod;
    if (hasBinary(modDirectories)) return DropTableSource::ModBinaryOnly;
    if (read(modBaseDirectories)) return DropTableSource::Mod;
    if (hasBinary(modBaseDirectories)) return DropTableSource::ModBinaryOnly;
    return read(vanillaDirectories)
        ? DropTableSource::Vanilla : DropTableSource::Missing;
}

// The key a specific unique or set item is stored under.
[[nodiscard]] inline auto DropUniqueKey(std::string_view index) -> std::string {
    return "u:" + std::string(index);
}
[[nodiscard]] inline auto DropSetItemKey(std::string_view index) -> std::string {
    return "s:" + std::string(index);
}

// Builds every row of the Drop Markers list from the active tables: the runes
// first, then every other misc item as its own row, then the uniques grouped
// by base item, then the sets grouped by base item. Nothing is listed by hand:
// a row exists because a table row does. Returns nullopt when an item table
// cannot be read.
[[nodiscard]] inline auto ParseDropCatalogue(const DropTables& tables)
        -> std::optional<std::vector<DropRow>> {
    using namespace DropMarkersDetail;
    std::vector<ItemTableRow> weaponRows;
    std::vector<ItemTableRow> armorRows;
    std::vector<ItemTableRow> miscRows;
    if (!ReadItemTable(tables.weapons, weaponRows)
        || !ReadItemTable(tables.armor, armorRows)
        || !ReadItemTable(tables.misc, miscRows)) {
        return std::nullopt;
    }

    // Item type code -> its display name, for the kind words of a row.
    std::map<std::string, std::string> typeNames;
    {
        const auto types = ReadTable(tables.itemTypes);
        const auto name = types.Column("ItemType");
        const auto code = types.Column("Code");
        for (const auto& row : types.rows) {
            const auto typeCode = Table::Cell(row, code);
            if (!typeCode.empty()) {
                typeNames.emplace(Lower(typeCode), Lower(Table::Cell(row, name)));
            }
        }
    }
    const auto kindWords = [&](std::string_view type) {
        auto words = Lower(type);
        const auto found = typeNames.find(words);
        if (found != typeNames.end() && !found->second.empty()
            && found->second != words) {
            words += ' ';
            words += found->second;
        }
        return words;
    };

    // Every base item by code, with the class id the client stores.
    std::map<std::string, BaseItem> bases;
    std::uint32_t classId = 0;
    const auto addBases = [&](const std::vector<ItemTableRow>& rows) {
        for (const auto& row : rows) {
            if (!row.code.empty()) {
                bases.emplace(std::string(row.code), BaseItem{
                    std::string(row.name), std::string(row.nameKey),
                    std::string(row.type), classId});
            }
            ++classId;
        }
    };
    addBases(weaponRows);
    addBases(armorRows);
    const auto miscBase = classId;
    addBases(miscRows);

    std::vector<DropRow> rows;
    // Runes, then every other misc item. A code the settings file cannot hold
    // as a key is left out.
    for (const auto wantRunes : {true, false}) {
        for (std::size_t index = 0; index < miscRows.size(); ++index) {
            const auto& row = miscRows[index];
            const auto isRune = row.type == "rune";
            if (isRune != wantRunes || !IsItemCode(row.code)
                || (!wantRunes && row.name.empty())) {
                continue;
            }
            DropRow entry;
            entry.code = std::string(row.code);
            entry.nameKey = std::string(row.nameKey.empty() ? row.code : row.nameKey);
            entry.name = std::string(row.name);
            entry.classId = miscBase + static_cast<std::uint32_t>(index);
            entry.kind = isRune ? DropRowKind::Rune : DropRowKind::Misc;
            entry.kindText = kindWords(row.type);
            entry.items.push_back({entry.code, entry.nameKey, entry.name, {}, {}, 0U});
            rows.push_back(std::move(entry));
        }
    }

    // Uniques and set items by base. The client's file index of an item is its
    // position among the table's rows, the Expansion separator not counted:
    // blank and disabled rows keep their number.
    std::map<std::string, std::string> setNameKeys;
    {
        const auto sets = ReadTable(tables.sets);
        const auto index = sets.Column("index");
        const auto name = sets.Column("name");
        for (const auto& row : sets.rows) {
            const auto setIndex = Table::Cell(row, index);
            if (setIndex.empty()) continue;
            const auto key = Table::Cell(row, name);
            setNameKeys.emplace(std::string(setIndex),
                                std::string(key.empty() ? setIndex : key));
        }
    }
    struct Group final {
        std::vector<DropItem> items{};
    };
    const auto group = [&](const std::string_view text, bool isSet) {
        std::map<std::string, Group> groups;
        std::map<std::string, std::uint32_t> seenKeys;
        const auto table = ReadTable(text);
        const auto index = table.Column("index");
        const auto code = table.Column(isSet ? "item" : "code");
        const auto setColumn = table.Column("set");
        const auto enabled = table.Column("enabled");
        const auto disabled = table.Column("disabled");
        std::uint32_t fileIndex = 0;
        for (const auto& row : table.rows) {
            const auto name = Table::Cell(row, index);
            if (Lower(name) == "expansion") continue;
            const auto rowNumber = fileIndex++;
            const auto base = std::string(Table::Cell(row, code));
            if (name.empty() || base.empty() || !bases.contains(base)) continue;
            if (Table::Cell(row, enabled) == "0"
                || Table::Cell(row, disabled) == "1") {
                continue;
            }
            auto key = isSet ? DropSetItemKey(name) : DropUniqueKey(name);
            if (!IsStorableKeyText(key)) continue;
            // A table that repeats a name still gets one key per item.
            const auto repeat = ++seenKeys[key];
            if (repeat > 1U) key += "#" + std::to_string(repeat);
            DropItem item;
            item.key = std::move(key);
            item.nameKey = std::string(name);
            item.name = std::string(name);
            if (isSet) {
                const auto setName = std::string(Table::Cell(row, setColumn));
                const auto found = setNameKeys.find(setName);
                item.detailKey = found != setNameKeys.end() ? found->second : setName;
                item.detail = setName;
            }
            item.fileIndex = rowNumber;
            groups[base].items.push_back(std::move(item));
        }
        for (auto& [base, members] : groups) {
            const auto& baseItem = bases.at(base);
            DropRow entry;
            entry.code = base;
            entry.nameKey = baseItem.nameKey.empty() ? base : baseItem.nameKey;
            entry.name = baseItem.name;
            entry.classId = baseItem.classId;
            entry.kind = isSet ? DropRowKind::SetBase : DropRowKind::UniqueBase;
            entry.kindText = kindWords(baseItem.type)
                + (isSet ? " set" : " unique");
            entry.items = std::move(members.items);
            rows.push_back(std::move(entry));
        }
    };
    group(tables.uniqueItems, false);
    group(tables.setItems, true);
    return rows;
}

// The rune row of an item code. The tables' `namestr` of a rune is its code.
[[nodiscard]] inline auto MakeRuneRow(
        std::string code, std::string name, std::uint32_t classId) -> DropRow {
    DropRow row;
    row.code = std::move(code);
    row.nameKey = row.code;
    row.name = std::move(name);
    row.classId = classId;
    row.kind = DropRowKind::Rune;
    row.kindText = "rune";
    row.items.push_back({row.code, row.nameKey, row.name, {}, {}, 0U});
    return row;
}

// Puts the runes of the loaded tables in place of the runes read from TXT. A
// code the settings file cannot hold as a key is left out.
inline void ReplaceRunes(std::vector<DropRow>& rows, std::vector<DropRow> runes) {
    std::erase_if(runes, [](const DropRow& row) {
        return !DropMarkersDetail::IsItemCode(row.code);
    });
    std::erase_if(rows, [](const DropRow& row) { return row.kind == DropRowKind::Rune; });
    rows.insert(rows.begin(), std::make_move_iterator(runes.begin()),
        std::make_move_iterator(runes.end()));
}

// Plain text: ChatCommandService.postLocalLine prints the line verbatim in its
// own colour and does not parse D2 colour codes, so a "\xC3\xBF" "c8" prefix
// showed literally as "ÿc8" in game (#1170 live check r3).
// `pattern` is the localized line with one "{item}" slot (word order varies by
// language). A pattern without the slot appends the name after a space.
[[nodiscard]] inline auto FormatDropLine(
        std::string_view pattern,
        std::string_view itemName) -> std::string {
    constexpr std::string_view Slot = "{item}";
    std::string line(pattern);
    const auto slot = line.find(Slot);
    if (slot == std::string::npos) {
        line.push_back(' ');
        line.append(itemName);
        return line;
    }
    line.replace(slot, Slot.size(), itemName);
    return line;
}

// The name a row's lines and its menu label use. A unique or set row names its
// base with the rarity ("Unique Ring", "Set Amulet"), never the specific item
// (#1173); `uniquePattern` and `setPattern` carry one "{base}" slot each.
[[nodiscard]] inline auto DropLabel(
        DropRowKind kind,
        std::string_view baseName,
        std::string_view uniquePattern,
        std::string_view setPattern) -> std::string {
    if (kind != DropRowKind::UniqueBase && kind != DropRowKind::SetBase) {
        return std::string(baseName);
    }
    std::string label(kind == DropRowKind::UniqueBase
                          ? uniquePattern : setPattern);
    constexpr std::string_view Slot = "{base}";
    const auto slot = label.find(Slot);
    if (slot == std::string::npos) {
        label.push_back(' ');
        label.append(baseName);
    } else {
        label.replace(slot, Slot.size(), baseName);
    }
    return label;
}

[[nodiscard]] inline auto DropRowLabel(
        const DropRow& row,
        std::string_view uniquePattern,
        std::string_view setPattern) -> std::string {
    if (row.specific) {
        // A set item names its set beside it: "Angelic Wings (Angelic Raiment)".
        const auto& detail = row.items.empty()
            ? std::string{} : row.items.front().detail;
        return detail.empty() ? row.name : row.name + " (" + detail + ")";
    }
    return DropLabel(row.kind, row.name, uniquePattern, setPattern);
}

// The name an announcement uses (#1174). A unique or set item is named by its
// rarity and base until it is identified; with "Name items before
// identification" on it is named by its own name, as the game localizes it.
// Runes and other misc items are always named by their own name.
[[nodiscard]] inline auto DropAnnouncementName(
        DropRowKind kind,
        std::string_view baseName,
        std::string_view itemName,
        bool nameItems,
        std::string_view uniquePattern,
        std::string_view setPattern) -> std::string {
    const auto rarity = kind == DropRowKind::UniqueBase
        || kind == DropRowKind::SetBase;
    if (rarity && nameItems && !itemName.empty()) return std::string(itemName);
    return DropLabel(kind, baseName, uniquePattern, setPattern);
}

// The rows the menu lists (#1174). With `nameItems` off they are the rows as
// they stand. With it on, every unique and set base row unfolds into one row
// per specific item, in table order; the rows keep their place among the
// others. A specific row ticks exactly the one key of its item, so the ticks
// are the same ones the base row reads, and the search still finds an item by
// its base: the base's name joins the row's kind words.
[[nodiscard]] inline auto ExpandDropRows(std::span<const DropRow> rows)
        -> std::vector<DropRow> {
    std::vector<DropRow> expanded;
    expanded.reserve(rows.size());
    for (const auto& row : rows) {
        if (row.kind != DropRowKind::UniqueBase
            && row.kind != DropRowKind::SetBase) {
            expanded.push_back(row);
            continue;
        }
        for (const auto& item : row.items) {
            DropRow entry;
            entry.code = row.code;
            entry.nameKey = item.nameKey;
            entry.name = item.name;
            entry.classId = row.classId;
            entry.kind = row.kind;
            entry.kindText = row.kindText + ' '
                + DropMarkersDetail::Lower(row.name);
            entry.items.push_back(item);
            entry.specific = true;
            expanded.push_back(std::move(entry));
        }
    }
    return expanded;
}

// The colour of a row's pop-up line and menu label: the rune orange, white for
// other misc items, the unique gold and the set green.
struct DropColour final {
    std::uint8_t red{};
    std::uint8_t green{};
    std::uint8_t blue{};
};

[[nodiscard]] constexpr auto DropRowColour(DropRowKind kind) noexcept
        -> DropColour {
    switch (kind) {
    case DropRowKind::Rune: return {255U, 168U, 0U};
    case DropRowKind::UniqueBase: return {199U, 179U, 119U};
    case DropRowKind::SetBase: return {0U, 220U, 0U};
    default: return {235U, 235U, 235U};
    }
}

[[nodiscard]] inline auto FormatRuneDroppedLine(std::string_view runeName)
        -> std::string {
    return FormatDropLine("{item} dropped", runeName);
}

// Which signals an announced item gets (#1171). The chat line and the pop-up
// are independent; a ticked chat line whose path is unavailable falls back to
// the pop-up, shown once even when the Pop-up column is ticked too.
struct DropSignals final {
    bool chatLine{};
    bool popup{};
};

[[nodiscard]] constexpr auto SelectDropSignals(
        bool chatLineTicked,
        bool popupTicked,
        bool chatPathAvailable) noexcept -> DropSignals {
    return {
        chatLineTicked && chatPathAvailable,
        popupTicked || (chatLineTicked && !chatPathAvailable),
    };
}

// Pop-up layout (#1171): centred horizontally, the first line about 18% down
// the screen, text height scaled to the screen height, later lines stacking
// downward. Shown about 9 seconds, fading out over the last 1.5.
inline constexpr float DropPopupTopFraction = 0.18F;
inline constexpr float DropPopupTextHeightFraction = 0.026F;
inline constexpr float DropPopupMinimumTextHeight = 14.0F;
inline constexpr float DropPopupLineSpacing = 1.2F;
inline constexpr float DropPopupLifetimeSeconds = 9.0F;
inline constexpr float DropPopupFadeSeconds = 1.5F;
inline constexpr std::size_t DropPopupMaximumLines = 6U;

[[nodiscard]] constexpr auto DropPopupTextHeight(float displayHeight) noexcept
        -> float {
    const auto scaled = displayHeight * DropPopupTextHeightFraction;
    return scaled < DropPopupMinimumTextHeight
        ? DropPopupMinimumTextHeight : scaled;
}

// The top edge of line `index` (0 is the oldest still shown).
[[nodiscard]] constexpr auto DropPopupLineTop(
        float displayHeight,
        std::size_t index) noexcept -> float {
    return displayHeight * DropPopupTopFraction
        + static_cast<float>(index) * DropPopupTextHeight(displayHeight)
            * DropPopupLineSpacing;
}

// Opacity at `ageSeconds` after the announcement: 1 until the fade starts,
// then linear to 0 at the end of the lifetime.
[[nodiscard]] constexpr auto DropPopupAlpha(float ageSeconds) noexcept
        -> float {
    if (ageSeconds < 0.0F) return 1.0F;
    if (ageSeconds >= DropPopupLifetimeSeconds) return 0.0F;
    const auto fadeStart = DropPopupLifetimeSeconds - DropPopupFadeSeconds;
    if (ageSeconds <= fadeStart) return 1.0F;
    return (DropPopupLifetimeSeconds - ageSeconds) / DropPopupFadeSeconds;
}

// Pillar (#1172): whether the Pillar column can work, and why not. The beam is
// the game's own overlay 182 attached through the client's add-overlay
// routine, so it needs that routine verified and the HD renderer.
enum class DropPillarAvailability : std::uint8_t {
    Available,
    // The add-overlay, remove-overlay or graphics-mode routine is missing or
    // its bytes did not match the verified image.
    RoutineUnverified,
    // Legacy graphics: the overlay is HD art.
    LegacyGraphics,
};

[[nodiscard]] constexpr auto DropPillarAvailabilityName(
        DropPillarAvailability availability) noexcept -> const char* {
    switch (availability) {
    case DropPillarAvailability::Available: return "available";
    case DropPillarAvailability::RoutineUnverified: return "routine-unverified";
    case DropPillarAvailability::LegacyGraphics: return "legacy-graphics";
    }
    return "unknown";
}

[[nodiscard]] constexpr auto ResolveDropPillarAvailability(
        bool routinesVerified,
        bool hdGraphics) noexcept -> DropPillarAvailability {
    if (!routinesVerified) return DropPillarAvailability::RoutineUnverified;
    if (!hdGraphics) return DropPillarAvailability::LegacyGraphics;
    return DropPillarAvailability::Available;
}

// What one item's beam needs now. The pillar policy is stateless: every pass
// reads the item's own overlay list, so a beam freed with its unit (pickup,
// leaving the game) is never touched again, and no beam is attached twice.
enum class DropPillarAction : std::uint8_t {
    Keep,
    Attach,
    Remove,
};

// A pillar belongs on every ticked item lying on the ground, the player's own
// drops and items a loot filter hides included, while the column works.
[[nodiscard]] constexpr auto PlanDropPillar(
        bool onGround,
        bool pillarTicked,
        DropPillarAvailability availability,
        bool hasPillar) noexcept -> DropPillarAction {
    const auto wanted = onGround && pillarTicked
        && availability == DropPillarAvailability::Available;
    if (wanted == hasPillar) return DropPillarAction::Keep;
    return wanted ? DropPillarAction::Attach : DropPillarAction::Remove;
}

// The announcement policy. One ground item is announced at most once per game,
// at its first sighting near the player, and only when its Chat line or Pop-up
// is ticked then (the caller passes either as `ticked`). An item the player carried is never announced: a rune that the player
// picks up and drops again is the player's own drop.
class DropAnnouncementPolicy final {
public:
    // A new game forgets every item.
    void NewGame() noexcept {
        announcedOrSeen_.clear();
        carried_.clear();
    }

    // The item was seen off the ground (inventory, stash, belt, cursor, worn).
    void ObserveCarried(std::uint32_t unitId) {
        carried_.insert(unitId);
    }

    // The item lies on the ground. `nearPlayer` is the observation range test.
    // Returns true when the caller must announce it now.
    [[nodiscard]] auto ObserveGround(
            std::uint32_t unitId,
            bool nearPlayer,
            bool ticked) {
        if (!nearPlayer) return false;
        if (carried_.contains(unitId)) return false;
        const auto inserted = announcedOrSeen_.insert(unitId).second;
        return inserted && ticked;
    }

    [[nodiscard]] auto SeenCount() const noexcept -> std::size_t {
        return announcedOrSeen_.size();
    }

private:
    std::unordered_set<std::uint32_t> announcedOrSeen_{};
    std::unordered_set<std::uint32_t> carried_{};
};

} // namespace RuffnecKk::MapSense
