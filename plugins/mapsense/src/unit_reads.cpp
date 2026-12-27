#include "unit_reads.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <optional>
#include <unordered_map>

namespace RuffnecKk::MapSense::UnitReads {
namespace {

constexpr std::uint32_t AlignmentStateId = 105U;
constexpr std::uint32_t AlignmentStatId = 172U;
// DataTableService refuses the code column of Items. The compiled row of D2R 3.4 holds it here;
// Runes() checks the row size and looks every code up again.
constexpr std::uint32_t ItemRowSize = 448U;
constexpr std::size_t ItemCodeOffset = 0x80U;

const D2RL::PluginContext* Context{};
const D2RL::UnitService* Units{};
const D2RL::StatService* Stats{};
const D2RL::DataTableService* Tables{};
const D2RL::WorldService* World{};
const D2RL::ItemService* ItemReads{};

constexpr std::uint32_t ItemModeOnGround = 3U;
constexpr std::size_t MaximumTooltipBytes = 8192U;

void LogFailureOnce(const char* service, const char* read, std::uint32_t result,
        std::atomic_bool& logged) noexcept {
    if (logged.exchange(true, std::memory_order_acq_rel)) return;
    char message[160]{};
    std::snprintf(message, sizeof(message), "MapSense: %s could not read %s (result %u).",
        service, read, static_cast<unsigned>(result));
    Context->LogWarn(message);
}

// A missing unit or record and a handle of the last game pass by themselves; anything else is
// logged once per read.
void LogWorldFailure(const char* read, D2RL::World::Result result, std::atomic_bool& logged) noexcept {
    if (result == D2RL::World::Result::NotFound || result == D2RL::World::Result::StaleHandle) return;
    LogFailureOnce("WorldService", read, static_cast<std::uint32_t>(result), logged);
}

struct ClassCache final {
    D2RL::DataTables::Bank bank{};
    std::uint64_t revision{};
    std::unordered_map<std::uint32_t, MonsterClassFlags> flags;
};
std::optional<ClassCache> Classes;

// The bank of the local player, kept for a moment at which the player cannot be read.
std::atomic<D2RL::DataTables::Bank> PlayerBank{};

auto CurrentBank() noexcept -> D2RL::DataTables::Bank {
    D2RL::Units::UnitInfo player{};
    if (LocalPlayer(player)) PlayerBank.store(player.bank, std::memory_order_release);
    return PlayerBank.load(std::memory_order_acquire);
}

auto ReadFlag(const D2RL::DataTables::RowView& row, const char* name, bool& flag) noexcept
        -> bool {
    D2RL::DataTables::ColumnInfo column{};
    column.structSize = sizeof(column);
    auto result = Tables->getColumnInfo(
        Context, D2RL::DataTables::TableId::MonStats, name, &column);
    D2RL::DataTables::ColumnValue value{};
    if (result == D2RL::DataTables::Result::Success) {
        value.structSize = sizeof(value);
        value.type = column.type;
        result = Tables->readColumn(Context, &row, &column, &value);
    }
    if (result != D2RL::DataTables::Result::Success) {
        // Busy and Unavailable pass once the tables are loaded.
        static bool logged{}; // UI thread
        if (!logged && result != D2RL::DataTables::Result::Busy
            && result != D2RL::DataTables::Result::Unavailable) {
            logged = true;
            char message[192]{};
            std::snprintf(message, sizeof(message),
                "MapSense: DataTableService could not read MonStats column %s (result %u); monster markers stay off.",
                name, static_cast<unsigned>(result));
            Context->LogWarn(message);
        }
        return false;
    }
    flag = value.integer != 0;
    return true;
}

} // namespace

auto Bind(const D2RL::PluginContext* context) noexcept -> bool {
    Context = context;
    Units = nullptr;
    const D2RL::UnitService* service{};
    if (context->QueryService(&service) != D2RL::ServiceQueryResult::Success
        || service == nullptr
        || service->serviceSize < offsetof(D2RL::UnitService, withNativeUnit) + sizeof(void*)
        || service->getLocalPlayer == nullptr || service->getUnitInfo == nullptr
        || service->getMonsterInfo == nullptr || service->handleFromNative == nullptr
        || service->handleFromIdentity == nullptr || service->forEachUnit == nullptr
        || service->getSessionInfo == nullptr || service->withNativeUnit == nullptr) {
        return false;
    }
    Units = service;
    return true;
}

auto BindTables(const D2RL::PluginContext* context) noexcept -> bool {
    Context = context;
    Tables = nullptr;
    PlayerBank.store(D2RL::DataTables::Bank{}, std::memory_order_release);
    const D2RL::DataTableService* tables{};
    if (context->QueryService(&tables) != D2RL::ServiceQueryResult::Success
        || tables == nullptr
        || tables->serviceSize < D2RL::DataTableServiceReadColumnFieldEnd
        || tables->getTable == nullptr || tables->getRow == nullptr
        || tables->findRowByCode == nullptr
        || tables->getColumnInfo == nullptr || tables->readColumn == nullptr) {
        return false;
    }
    Tables = tables;
    return true;
}

auto BindMonsters(const D2RL::PluginContext* context) noexcept -> bool {
    Stats = nullptr;
    Classes.reset();
    const D2RL::StatService* stats{};
    if (Units == nullptr
        || context->QueryService(&stats) != D2RL::ServiceQueryResult::Success
        || stats == nullptr
        || stats->serviceSize < D2RL::StatServiceReadStateStatFieldEnd
        || stats->readStat == nullptr || stats->readStateStat == nullptr
        || !BindTables(context)) {
        return false;
    }
    Stats = stats;
    return true;
}

auto BindWorld(const D2RL::PluginContext* context) noexcept -> bool {
    Context = context;
    World = nullptr;
    const D2RL::WorldService* service{};
    if (context->QueryService(&service) != D2RL::ServiceQueryResult::Success
        || !D2RL::HasWorldServiceField(service, D2RL::WorldServiceGetQuestFlagFieldEnd)
        || service->getObjectInfo == nullptr || service->getQuestFlag == nullptr) {
        return false;
    }
    World = service;
    return true;
}

auto BindItems(const D2RL::PluginContext* context) noexcept -> bool {
    ItemReads = nullptr;
    const D2RL::ItemService* service{};
    if (Units == nullptr
        || context->QueryService(&service) != D2RL::ServiceQueryResult::Success
        || !D2RL::HasItemServiceField(service, D2RL::ItemServiceUnitReadsFieldEnd)
        || service->getItemInfoForUnit == nullptr
        || service->getItemTooltipForUnit == nullptr) {
        return false;
    }
    ItemReads = service;
    return true;
}

auto Info(D2RL::UnitHandle unit, D2RL::Units::UnitInfo& info) noexcept -> bool {
    info = {};
    info.structSize = D2RL::Units::UnitInfoSize;
    return Units != nullptr && unit != D2RL::InvalidUnitHandle
        && Units->getUnitInfo(Context, unit, &info) == D2RL::Units::Result::Success;
}

auto LocalPlayer(D2RL::Units::UnitInfo& info) noexcept -> bool {
    D2RL::UnitHandle player{};
    return Units != nullptr
        && Units->getLocalPlayer(Context, &player) == D2RL::Units::Result::Success
        && Info(player, info);
}

auto HandleFromNative(const void* unit) noexcept -> std::optional<D2RL::UnitHandle> {
    if (unit == nullptr) return D2RL::InvalidUnitHandle;
    if (Units == nullptr) return std::nullopt;
    D2RL::UnitHandle handle{};
    const auto result = Units->handleFromNative(
        Context, static_cast<const D2RL::Native::Unit*>(unit), &handle);
    if (result == D2RL::Units::Result::Success) return handle;
    if (result == D2RL::Units::Result::NotFound) return D2RL::InvalidUnitHandle;
    return std::nullopt;
}

auto InfoFromNative(const void* unit, D2RL::Units::UnitInfo& info) noexcept -> bool {
    return Info(HandleFromNative(unit).value_or(D2RL::InvalidUnitHandle), info);
}

auto IsLocalPlayer(const void* unit) noexcept -> std::optional<bool> {
    if (unit == nullptr) return false;
    if (Units == nullptr) return std::nullopt;
    D2RL::UnitHandle player{};
    const auto result = Units->getLocalPlayer(Context, &player);
    // Between two games there is no local player.
    if (result == D2RL::Units::Result::NotFound || result == D2RL::Units::Result::Unavailable) {
        return false;
    }
    if (result != D2RL::Units::Result::Success) return std::nullopt;
    const auto handle = HandleFromNative(unit);
    if (!handle) return std::nullopt;
    return *handle != D2RL::InvalidUnitHandle && *handle == player;
}

auto Difficulty() noexcept -> std::optional<std::uint8_t> {
    D2RL::Units::SessionInfo session{};
    session.structSize = D2RL::Units::SessionInfoSize;
    if (Units == nullptr
        || Units->getSessionInfo(Context, &session) != D2RL::Units::Result::Success
        || session.difficulty > 2U) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>(session.difficulty);
}

auto Handle(const D2RL::Lifecycle::UnitIdentity& identity) noexcept -> D2RL::UnitHandle {
    D2RL::UnitHandle handle{};
    return Units != nullptr
            && Units->handleFromIdentity(Context, &identity, &handle)
                == D2RL::Units::Result::Success
        ? handle
        : D2RL::InvalidUnitHandle;
}

auto ForEach(std::uint32_t kindMask, D2RL::Units::UnitCallback callback, void* userData) noexcept
        -> bool {
    D2RL::Units::UnitQuery query{};
    query.structSize = D2RL::Units::UnitQuerySize;
    query.kindMask = kindMask;
    query.classId = D2RL::Units::InvalidUnitId;
    return Units != nullptr
        && Units->forEachUnit(Context, &query, callback, userData, nullptr)
            == D2RL::Units::Result::Success;
}

auto WithNative(D2RL::UnitHandle unit, D2RL::Units::NativeUnitCallback callback, void* userData) noexcept
        -> bool {
    return Units != nullptr
        && Units->withNativeUnit(Context, unit, callback, userData)
            == D2RL::Units::Result::Success;
}

auto Monster(D2RL::UnitHandle unit, D2RL::Units::MonsterInfo& info) noexcept -> bool {
    info = {};
    info.structSize = D2RL::Units::MonsterInfoSize;
    return Units != nullptr
        && Units->getMonsterInfo(Context, unit, &info) == D2RL::Units::Result::Success
        && info.structSize >= D2RL::Units::MonsterInfoHirelingActFieldEnd;
}

auto Stat(D2RL::UnitHandle unit, std::uint32_t statId, std::int32_t& value) noexcept -> bool {
    return Stats != nullptr
        && Stats->readStat(
               Context, unit, statId, 0U, D2RL::Stats::ValueKind::Effective, &value)
            == D2RL::Stats::Result::Success;
}

auto Alignment(D2RL::UnitHandle unit, std::int32_t& value) noexcept -> bool {
    value = 0;
    if (Stats == nullptr) return false;
    const auto result = Stats->readStateStat(
        Context, unit, AlignmentStateId, AlignmentStatId, 0U, &value);
    if (result == D2RL::Stats::Result::NotFound) {
        value = 0;
        return true;
    }
    return result == D2RL::Stats::Result::Success;
}

auto LocalQuestFlag(std::uint32_t questState, std::uint32_t bit) noexcept -> std::optional<bool> {
    static std::atomic_bool logged{};
    D2RL::UnitHandle player{};
    if (World == nullptr || Units == nullptr
        || Units->getLocalPlayer(Context, &player) != D2RL::Units::Result::Success) {
        return std::nullopt;
    }
    bool flag{};
    const auto result = World->getQuestFlag(Context, player, questState, bit, &flag);
    if (result != D2RL::World::Result::Success) {
        LogWorldFailure("the quest record", result, logged);
        return std::nullopt;
    }
    return flag;
}

auto ShrineType(D2RL::UnitHandle object, std::uint32_t& shrineType) noexcept -> bool {
    static std::atomic_bool logged{};
    if (World == nullptr) return false;
    D2RL::World::ObjectInfo info{};
    info.structSize = D2RL::World::ObjectInfoSize;
    const auto result = World->getObjectInfo(Context, object, &info);
    if (result != D2RL::World::Result::Success) {
        LogWorldFailure("a shrine", result, logged);
        return false;
    }
    shrineType = info.shrineType;
    return shrineType != D2RL::Units::InvalidUnitId;
}

auto MonsterClass(
        D2RL::DataTables::Bank bank,
        std::uint32_t classId,
        MonsterClassFlags& flags) noexcept -> bool {
    if (Tables == nullptr) return false;
    D2RL::DataTables::RowView row{};
    row.structSize = D2RL::DataTables::RowViewSize;
    if (Tables->getRow(Context, bank, D2RL::DataTables::TableId::MonStats, classId, &row)
        != D2RL::DataTables::Result::Success) {
        return false;
    }
    try {
        if (!Classes || Classes->bank != bank || Classes->revision != row.revision) {
            Classes.emplace();
            Classes->bank = bank;
            Classes->revision = row.revision;
        }
        if (const auto known = Classes->flags.find(classId); known != Classes->flags.end()) {
            flags = known->second;
            return true;
        }
        MonsterClassFlags read{};
        if (!ReadFlag(row, "killable", read.killable) || !ReadFlag(row, "npc", read.npc)
            || !ReadFlag(row, "interact", read.interact)
            || !ReadFlag(row, "inTown", read.inTown)) {
            return false;
        }
        Classes->flags.emplace(classId, read);
        flags = read;
        return true;
    } catch (...) {
        return false;
    }
}

auto Objects(ObjectRows& rows) noexcept -> bool {
    using namespace D2RL::DataTables;
    if (Tables == nullptr) return false;
    rows = {};
    rows.bank = CurrentBank();
    if (rows.bank == Bank{}) return false;
    TableView table{};
    table.structSize = TableViewSize;
    auto result = Tables->getTable(Context, rows.bank, TableId::Objects, &table);
    if (result == Result::Success) {
        rows.count = table.rowCount;
        rows.subClass.structSize = ColumnInfoSize;
        result = Tables->getColumnInfo(Context, TableId::Objects, "SubClass", &rows.subClass);
    }
    if (result == Result::Success) return true;
    // Busy and Unavailable pass once the tables are loaded.
    static std::atomic_bool logged{};
    if (result != Result::Busy && result != Result::Unavailable
        && !logged.exchange(true, std::memory_order_acq_rel)) {
        char message[192]{};
        std::snprintf(message, sizeof(message),
            "MapSense: DataTableService could not read Objects SubClass (result %u); waypoint and exit labels and navigation lines stay off.",
            static_cast<unsigned>(result));
        Context->LogWarn(message);
    }
    return false;
}

auto ObjectSubClass(
        const ObjectRows& rows, std::uint32_t classId, std::uint32_t& subClass) noexcept -> bool {
    using namespace D2RL::DataTables;
    if (Tables == nullptr) return false;
    RowView row{};
    row.structSize = RowViewSize;
    ColumnValue value{};
    value.structSize = ColumnValueSize;
    value.type = rows.subClass.type;
    if (Tables->getRow(Context, rows.bank, TableId::Objects, classId, &row) != Result::Success
        || Tables->readColumn(Context, &row, &rows.subClass, &value) != Result::Success) {
        return false;
    }
    subClass = static_cast<std::uint32_t>(value.integer);
    return true;
}

auto AutomapLayer(
        D2RL::DataTables::Bank bank,
        std::int32_t levelId,
        std::int32_t& layer) noexcept -> ReadResult {
    using namespace D2RL::DataTables;
    if (Tables == nullptr) return ReadResult::NotReady;
    if (levelId <= 0) return ReadResult::None;
    RowView row{};
    row.structSize = RowViewSize;
    auto result = Tables->getRow(
        Context, bank, TableId::LevelDefs, static_cast<std::uint32_t>(levelId), &row);
    if (result == Result::NotFound || result == Result::OutOfRange) return ReadResult::None;
    ColumnInfo column{};
    column.structSize = ColumnInfoSize;
    ColumnValue value{};
    value.structSize = ColumnValueSize;
    if (result == Result::Success) {
        result = Tables->getColumnInfo(Context, TableId::LevelDefs, "Layer", &column);
    }
    if (result == Result::Success) {
        value.type = column.type;
        result = Tables->readColumn(Context, &row, &column, &value);
    }
    if (result != Result::Success) {
        // Busy and Unavailable pass once the tables are loaded.
        static std::atomic_bool logged{};
        if (result != Result::Busy && result != Result::Unavailable) {
            LogFailureOnce("DataTableService", "LevelDefs Layer (Reveal Map and labels stay off)",
                static_cast<std::uint32_t>(result), logged);
        }
        return ReadResult::NotReady;
    }
    if (value.integer < 0) return ReadResult::None;
    layer = static_cast<std::int32_t>(value.integer);
    return ReadResult::Value;
}

auto ItemById(std::uint32_t unitId) noexcept -> std::optional<ItemState> {
    if (Units == nullptr || ItemReads == nullptr) return std::nullopt;
    const auto identity = D2RL::Units::Identity(D2RL::Lifecycle::UnitType::Item, unitId);
    ItemState item{};
    auto result = Units->handleFromIdentity(Context, &identity, &item.handle);
    D2RL::Units::UnitInfo unit{};
    unit.structSize = D2RL::Units::UnitInfoSize;
    if (result == D2RL::Units::Result::Success) {
        result = Units->getUnitInfo(Context, item.handle, &unit);
    }
    if (result == D2RL::Units::Result::NotFound || result == D2RL::Units::Result::StaleHandle) {
        return ItemState{};
    }
    if (result != D2RL::Units::Result::Success) return std::nullopt;
    D2RL::Items::ItemInfo info{};
    info.structSize = D2RL::Items::ItemInfoSize;
    const auto itemResult = ItemReads->getItemInfoForUnit(Context, item.handle, &info);
    if (itemResult == D2RL::Items::Result::NotFound
        || itemResult == D2RL::Items::Result::StaleHandle) {
        return ItemState{};
    }
    if (itemResult != D2RL::Items::Result::Success) {
        static std::atomic_bool logged{};
        LogFailureOnce("ItemService", "a ground item", static_cast<std::uint32_t>(itemResult), logged);
        return std::nullopt;
    }
    item.onGround = unit.mode == ItemModeOnGround;
    item.identified = (info.stateFlags & D2RL::Items::ItemStateIdentified) != 0U;
    return item;
}

auto ItemTooltip(D2RL::UnitHandle item, std::string& text) noexcept -> bool {
    text.clear();
    if (ItemReads == nullptr || item == D2RL::InvalidUnitHandle) return false;
    // One call: asking for the size first would build the text twice.
    char buffer[MaximumTooltipBytes + 1U]{};
    const auto result = ItemReads->getItemTooltipForUnit(
        Context, item, buffer, static_cast<std::uint32_t>(sizeof(buffer)), nullptr);
    if (result != D2RL::Items::Result::Success) {
        static std::atomic_bool logged{};
        if (result != D2RL::Items::Result::NotFound
            && result != D2RL::Items::Result::StaleHandle) {
            LogFailureOnce("ItemService", "an item tooltip", static_cast<std::uint32_t>(result), logged);
        }
        return false;
    }
    try {
        text.assign(buffer, strnlen(buffer, sizeof(buffer)));
    } catch (...) {
        return false;
    }
    return !text.empty();
}

// Gems has one row for each gem and rune; only runes have a letter. Its code column links to the
// item row.
auto Runes(std::vector<RuneRow>& runes) noexcept -> bool {
    using namespace D2RL::DataTables;
    runes.clear();
    if (Tables == nullptr) return false;
    const auto bank = CurrentBank();
    if (bank == Bank{}) return false;
    TableView table{};
    table.structSize = TableViewSize;
    ColumnInfo letter{};
    ColumnInfo name{};
    ColumnInfo code{};
    const auto column = [](const char* columnName, ColumnType type, ColumnInfo& info) {
        info.structSize = ColumnInfoSize;
        return Tables->getColumnInfo(Context, TableId::Gems, columnName, &info) == Result::Success
            && info.type == type;
    };
    if (Tables->getTable(Context, bank, TableId::Gems, &table) != Result::Success
        || !column("letter", ColumnType::Ascii, letter)
        || !column("name", ColumnType::Ascii, name)
        || !column("code", ColumnType::Link32, code)) {
        return false;
    }
    try {
        std::vector<RuneRow> found;
        for (std::uint32_t index = 0U; index < table.rowCount; ++index) {
            RowView gem{};
            gem.structSize = RowViewSize;
            char text[64]{};
            const auto read = [&](const ColumnInfo& info, ColumnValue& value) {
                value.structSize = ColumnValueSize;
                value.type = info.type;
                return Tables->readColumn(Context, &gem, &info, &value) == Result::Success;
            };
            ColumnValue letterValue{};
            letterValue.text = text;
            letterValue.textSize = sizeof(text);
            if (Tables->getRow(Context, bank, TableId::Gems, index, &gem) != Result::Success
                || !read(letter, letterValue)) {
                return false;
            }
            if (text[0] == '\0') continue;
            ColumnValue nameValue{};
            nameValue.text = text;
            nameValue.textSize = sizeof(text);
            ColumnValue itemValue{};
            RowView item{};
            item.structSize = RowViewSize;
            if (!read(name, nameValue) || !read(code, itemValue) || itemValue.integer < 0
                || Tables->getRow(Context, bank, TableId::Items,
                       static_cast<std::uint32_t>(itemValue.integer), &item) != Result::Success
                || item.row == nullptr || item.rowSize != ItemRowSize) {
                return false;
            }
            RuneRow rune{};
            rune.name = text;
            rune.classId = item.rowIndex;
            std::uint32_t packed{};
            std::memcpy(&packed,
                static_cast<const std::uint8_t*>(item.row) + ItemCodeOffset, sizeof(packed));
            RowView same{};
            same.structSize = RowViewSize;
            if (Tables->findRowByCode(Context, bank, TableId::Items, packed, &same)
                    != Result::Success
                || same.rowIndex != rune.classId) {
                return false;
            }
            char itemCode[sizeof(packed) + 1U]{};
            std::memcpy(itemCode, &packed, sizeof(packed));
            rune.code = itemCode; // three letters are padded with a space
            rune.code.erase(rune.code.find_last_not_of(' ') + 1U);
            found.push_back(std::move(rune));
        }
        std::sort(found.begin(), found.end(), [](const RuneRow& left, const RuneRow& right) {
            return left.classId < right.classId;
        });
        runes = std::move(found);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace RuffnecKk::MapSense::UnitReads
