// Checks the reads of unit_reads.cpp against a fake D2RLoader: a value, a "no", and no answer.
#include "unit_reads.hpp"

#include <array>
#include <cstdio>
#include <cstring>
#include <string>

using namespace RuffnecKk::MapSense;

namespace {

int Failures{};
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, #x); ++Failures; } } while (false)

constexpr D2RL::UnitHandle Player = 7U;
constexpr D2RL::UnitHandle Shrine = 9U;
constexpr D2RL::UnitHandle Item = 11U;
constexpr std::uint32_t ItemUnitId = 1234U;

D2RL::Units::Result PlayerResult = D2RL::Units::Result::Success;
D2RL::World::Result WorldResult = D2RL::World::Result::Success;
bool Flag{};
std::uint32_t ShrineRow{};
int Warnings{};

auto GetLocalPlayer(const D2RL::PluginContext*, D2RL::UnitHandle* unit) noexcept -> D2RL::Units::Result {
    *unit = Player;
    return PlayerResult;
}
// The local player and one item; native units are the addresses of PlayerUnit and ItemUnit.
int PlayerUnit{};
int ItemUnit{};
int UnlistedUnit{};
D2RL::Units::Result NativeResult = D2RL::Units::Result::Success;
D2RL::Units::Result IdentityResult = D2RL::Units::Result::Success;
D2RL::Units::Result ItemUnitResult = D2RL::Units::Result::Success;
std::uint32_t ItemMode = 3U;
auto GetUnitInfo(const D2RL::PluginContext*, D2RL::UnitHandle unit, D2RL::Units::UnitInfo* info) noexcept
        -> D2RL::Units::Result {
    CHECK(info->structSize == D2RL::Units::UnitInfoSize);
    if (unit == Item) {
        info->mode = ItemMode;
        return ItemUnitResult;
    }
    CHECK(unit == Player);
    info->bank = D2RL::DataTables::Bank::Rotw;
    return D2RL::Units::Result::Success;
}
D2RL::Units::Result SessionResult = D2RL::Units::Result::Success;
std::uint32_t SessionDifficulty{};
auto GetSessionInfo(const D2RL::PluginContext*, D2RL::Units::SessionInfo* info) noexcept
        -> D2RL::Units::Result {
    CHECK(info->structSize == D2RL::Units::SessionInfoSize);
    info->difficulty = SessionDifficulty;
    return SessionResult;
}
auto GetMonsterInfo(const D2RL::PluginContext*, D2RL::UnitHandle, D2RL::Units::MonsterInfo*) noexcept
        -> D2RL::Units::Result { return D2RL::Units::Result::NotFound; }
auto FromNative(const D2RL::PluginContext*, const D2RL::Native::Unit* unit, D2RL::UnitHandle* handle) noexcept
        -> D2RL::Units::Result {
    if (NativeResult != D2RL::Units::Result::Success) return NativeResult;
    const void* const address = unit;
    if (address == &PlayerUnit) *handle = Player;
    else if (address == &ItemUnit) *handle = Item;
    else return D2RL::Units::Result::NotFound;
    return D2RL::Units::Result::Success;
}
auto FromIdentity(const D2RL::PluginContext*, const D2RL::Lifecycle::UnitIdentity* identity,
        D2RL::UnitHandle* handle) noexcept -> D2RL::Units::Result {
    if (IdentityResult != D2RL::Units::Result::Success) return IdentityResult;
    if (identity->type != D2RL::Lifecycle::UnitType::Item || identity->id != ItemUnitId) {
        return D2RL::Units::Result::NotFound;
    }
    *handle = Item;
    return D2RL::Units::Result::Success;
}
D2RL::Items::Result ItemResult = D2RL::Items::Result::Success;
std::uint32_t ItemFlags = D2RL::Items::ItemStateIdentified;
std::string TooltipText;
auto GetItemInfo(const D2RL::PluginContext*, D2RL::UnitHandle item, D2RL::Items::ItemInfo* info) noexcept
        -> D2RL::Items::Result {
    CHECK(item == Item && info->structSize == D2RL::Items::ItemInfoSize);
    if (ItemResult == D2RL::Items::Result::Success) info->stateFlags = ItemFlags;
    return ItemResult;
}
auto GetItemTooltip(const D2RL::PluginContext*, D2RL::UnitHandle item, char* text, std::uint32_t size,
        std::uint32_t*) noexcept -> D2RL::Items::Result {
    CHECK(item == Item);
    if (ItemResult != D2RL::Items::Result::Success) return ItemResult;
    if (TooltipText.size() >= size) return D2RL::Items::Result::BufferTooSmall;
    std::memcpy(text, TooltipText.c_str(), TooltipText.size() + 1U);
    return D2RL::Items::Result::Success;
}
auto ForEach(const D2RL::PluginContext*, const D2RL::Units::UnitQuery*, D2RL::Units::UnitCallback, void*,
        std::uint32_t*) noexcept -> D2RL::Units::Result { return D2RL::Units::Result::Success; }
auto WithNative(const D2RL::PluginContext*, D2RL::UnitHandle, D2RL::Units::NativeUnitCallback, void*) noexcept
        -> D2RL::Units::Result { return D2RL::Units::Result::NotFound; }

auto GetQuestFlag(const D2RL::PluginContext*, D2RL::UnitHandle player, std::uint32_t state,
        std::uint32_t bit, bool* flag) noexcept -> D2RL::World::Result {
    CHECK(player == Player && state == 14U && bit == 0U);
    if (WorldResult == D2RL::World::Result::Success) *flag = Flag;
    return WorldResult;
}
auto GetObjectInfo(const D2RL::PluginContext*, D2RL::UnitHandle object,
        D2RL::World::ObjectInfo* info) noexcept -> D2RL::World::Result {
    CHECK(object == Shrine && info->structSize == D2RL::World::ObjectInfoSize);
    if (WorldResult == D2RL::World::Result::Success) info->shrineType = ShrineRow;
    return WorldResult;
}

// Objects: 600 rows; only row 119 is a waypoint.
D2RL::DataTables::Result TableResult = D2RL::DataTables::Result::Success;
constexpr D2RL::DataTables::ColumnInfo SubClass{
    .structSize = D2RL::DataTables::ColumnInfoSize,
    .tableId = D2RL::DataTables::TableId::Objects,
    .type = D2RL::DataTables::ColumnType::Int8,
    .offset = 0x127U,
    .size = 1U};
// Gems: row 0 is a gem without a letter; rows 1 and 2 are runes, not in item order. Items: 10 rows
// whose code sits at 0x80.
struct Gem final { const char* letter; const char* name; int item; };
constexpr std::array<Gem, 3U> GemRows{{{"", "Ruby", 4}, {"Tal", "Tal Rune", 8}, {"El", "El Rune", 7}}};
std::array<std::array<std::uint8_t, 448U>, 10U> ItemRows{};
std::uint32_t ItemRowBytes = 448U;
std::uint32_t FoundOffset{};
auto FindRowByCode(const D2RL::PluginContext*, D2RL::DataTables::Bank, D2RL::DataTables::TableId id,
        std::uint32_t code, D2RL::DataTables::RowView* row) noexcept -> D2RL::DataTables::Result {
    CHECK(id == D2RL::DataTables::TableId::Items);
    for (std::uint32_t index = 0U; index < ItemRows.size(); ++index) {
        if (std::memcmp(ItemRows[index].data() + 0x80U, &code, sizeof(code)) == 0) {
            row->rowIndex = index + FoundOffset;
            return D2RL::DataTables::Result::Success;
        }
    }
    return D2RL::DataTables::Result::NotFound;
}
auto GetTable(const D2RL::PluginContext*, D2RL::DataTables::Bank bank, D2RL::DataTables::TableId id,
        D2RL::DataTables::TableView* view) noexcept -> D2RL::DataTables::Result {
    CHECK(bank == D2RL::DataTables::Bank::Rotw);
    if (id == D2RL::DataTables::TableId::Gems) {
        view->rowCount = static_cast<std::uint32_t>(GemRows.size());
        return TableResult;
    }
    CHECK(id == D2RL::DataTables::TableId::Objects);
    view->rowCount = 600U;
    return D2RL::DataTables::Result::Success;
}
D2RL::DataTables::Bank RowBank = D2RL::DataTables::Bank::Rotw;
D2RL::DataTables::Result LayerValueResult = D2RL::DataTables::Result::Success;
D2RL::DataTables::Result LevelDefsEnd = D2RL::DataTables::Result::NotFound;
D2RL::DataTables::Result LayerResult = D2RL::DataTables::Result::Success;
auto GetRow(const D2RL::PluginContext*, D2RL::DataTables::Bank bank, D2RL::DataTables::TableId id,
        std::uint32_t index, D2RL::DataTables::RowView* row) noexcept -> D2RL::DataTables::Result {
    CHECK(bank == RowBank);
    row->rowIndex = index;
    row->tableId = id;
    if (id == D2RL::DataTables::TableId::Items) {
        if (index >= ItemRows.size()) return D2RL::DataTables::Result::NotFound;
        row->row = ItemRows[index].data();
        row->rowSize = ItemRowBytes;
        return D2RL::DataTables::Result::Success;
    }
    if (id == D2RL::DataTables::TableId::Gems) return D2RL::DataTables::Result::Success;
    // LevelDefs: 150 rows; the layer of a row is its number, and row 0 to 9 have none.
    if (id == D2RL::DataTables::TableId::LevelDefs) {
        if (TableResult != D2RL::DataTables::Result::Success) return TableResult;
        return index < 150U ? D2RL::DataTables::Result::Success : LevelDefsEnd;
    }
    CHECK(id == D2RL::DataTables::TableId::Objects);
    return index < 600U ? D2RL::DataTables::Result::Success : D2RL::DataTables::Result::NotFound;
}
auto GetColumnInfo(const D2RL::PluginContext*, D2RL::DataTables::TableId id, const char* name,
        D2RL::DataTables::ColumnInfo* info) noexcept -> D2RL::DataTables::Result {
    if (id == D2RL::DataTables::TableId::Gems) {
        const std::string column(name);
        info->type = column == "code" ? D2RL::DataTables::ColumnType::Link32
                                      : D2RL::DataTables::ColumnType::Ascii;
        info->offset = column == "name" ? 0U : column == "letter" ? 0x20U : 0x28U;
        return TableResult;
    }
    if (id == D2RL::DataTables::TableId::LevelDefs) {
        CHECK(std::string(name) == "Layer");
        info->tableId = id;
        info->type = D2RL::DataTables::ColumnType::Int32;
        return LayerResult;
    }
    CHECK(std::string(name) == "SubClass");
    if (TableResult == D2RL::DataTables::Result::Success) *info = SubClass;
    return TableResult;
}
auto ReadColumn(const D2RL::PluginContext*, const D2RL::DataTables::RowView* row,
        const D2RL::DataTables::ColumnInfo* column, D2RL::DataTables::ColumnValue* value) noexcept
        -> D2RL::DataTables::Result {
    if (row->tableId == D2RL::DataTables::TableId::Gems) {
        const auto& gem = GemRows[row->rowIndex];
        if (column->type == D2RL::DataTables::ColumnType::Link32) value->integer = gem.item;
        else std::snprintf(value->text, value->textSize, "%s", column->offset == 0U ? gem.name : gem.letter);
        return D2RL::DataTables::Result::Success;
    }
    if (row->tableId == D2RL::DataTables::TableId::LevelDefs) {
        CHECK(value->type == D2RL::DataTables::ColumnType::Int32);
        value->integer = row->rowIndex < 10U ? -1 : static_cast<std::int32_t>(row->rowIndex);
        return LayerValueResult;
    }
    CHECK(column->offset == SubClass.offset && value->type == SubClass.type);
    value->integer = row->rowIndex == 119U ? 0x40 : row->rowIndex == 129U ? -128 : 0;
    return D2RL::DataTables::Result::Success;
}

D2RL::DataTableService Tables{};
D2RL::UnitService Units{};
D2RL::WorldService World{};
D2RL::ItemService Items{};
bool ItemsPresent = true;

auto Query(const D2RL::PluginContext*, D2RL::ServiceId id, std::uint32_t, const void** service) noexcept
        -> D2RL::ServiceQueryResult {
    if (id == D2RL::UnitService::Id) *service = &Units;
    else if (id == D2RL::WorldService::Id) *service = &World;
    else if (id == D2RL::DataTableService::Id) *service = &Tables;
    else if (id == D2RL::ItemService::Id && ItemsPresent) *service = &Items;
    else return D2RL::ServiceQueryResult::Unavailable;
    return D2RL::ServiceQueryResult::Success;
}
void Warn(const D2RL::PluginContext*, const char*) noexcept { ++Warnings; }

} // namespace

int main() {
    Units.serviceSize = sizeof(Units);
    Units.getLocalPlayer = GetLocalPlayer;
    Units.getUnitInfo = GetUnitInfo;
    Units.getMonsterInfo = GetMonsterInfo;
    Units.handleFromNative = FromNative;
    Units.handleFromIdentity = FromIdentity;
    Units.forEachUnit = ForEach;
    Units.withNativeUnit = WithNative;
    Units.getSessionInfo = GetSessionInfo;
    Items.serviceSize = sizeof(Items);
    Items.serviceVersion = D2RL::ItemService::AbiVersion;
    Items.getItemInfoForUnit = GetItemInfo;
    Items.getItemTooltipForUnit = GetItemTooltip;
    World.serviceSize = sizeof(World);
    World.getQuestFlag = GetQuestFlag;
    World.getObjectInfo = GetObjectInfo;
    Tables.serviceSize = sizeof(Tables);
    Tables.getTable = GetTable;
    Tables.getRow = GetRow;
    Tables.findRowByCode = FindRowByCode;
    Tables.getColumnInfo = GetColumnInfo;
    Tables.readColumn = ReadColumn;
    D2RL::PluginApi api{};
    api.apiSize = sizeof(api);
    api.logWarn = Warn;
    api.queryService = Query;
    D2RL::PluginContext context{};
    context.contextSize = sizeof(context);
    context.abiVersion = D2RL_PLUGIN_ABI_VERSION;
    context.api = &api;

    std::uint32_t row{};
    CHECK(!UnitReads::LocalQuestFlag(14U, 0U)); // nothing bound yet
    CHECK(!UnitReads::ShrineType(Shrine, row));
    std::int32_t layer{};
    std::string tooltip;
    CHECK(!UnitReads::HandleFromNative(&PlayerUnit).has_value());
    CHECK(!UnitReads::IsLocalPlayer(&PlayerUnit).has_value());
    CHECK(!UnitReads::Difficulty().has_value());
    CHECK(UnitReads::AutomapLayer(D2RL::DataTables::Bank::Rotw, 40, layer)
        == UnitReads::ReadResult::NotReady);
    CHECK(!UnitReads::ItemById(ItemUnitId).has_value());
    CHECK(!UnitReads::ItemTooltip(Item, tooltip));
    CHECK(!UnitReads::BindItems(&context)); // UnitService first

    // A loader whose WorldService ends before getQuestFlag is refused.
    World.serviceSize = D2RL::WorldServiceGetObjectInfoFieldEnd;
    CHECK(!UnitReads::BindWorld(&context));
    World.serviceSize = sizeof(World);
    Units.getSessionInfo = nullptr;
    CHECK(!UnitReads::Bind(&context));
    Units.getSessionInfo = GetSessionInfo;
    CHECK(UnitReads::Bind(&context));
    CHECK(UnitReads::BindWorld(&context));

    // "Not granted" and "granted" are values; a record that cannot be read is neither.
    CHECK(UnitReads::LocalQuestFlag(14U, 0U) == std::optional<bool>{false});
    Flag = true;
    CHECK(UnitReads::LocalQuestFlag(14U, 0U) == std::optional<bool>{true});
    WorldResult = D2RL::World::Result::NotFound;
    CHECK(!UnitReads::LocalQuestFlag(14U, 0U).has_value());
    CHECK(Warnings == 0);
    WorldResult = D2RL::World::Result::WrongThread;
    CHECK(!UnitReads::LocalQuestFlag(14U, 0U).has_value());
    CHECK(!UnitReads::LocalQuestFlag(14U, 0U).has_value());
    CHECK(Warnings == 1);
    WorldResult = D2RL::World::Result::Success;
    PlayerResult = D2RL::Units::Result::NotFound;
    CHECK(!UnitReads::LocalQuestFlag(14U, 0U).has_value());
    PlayerResult = D2RL::Units::Result::Success;

    ShrineRow = 12U;
    CHECK(UnitReads::ShrineType(Shrine, row) && row == 12U);
    ShrineRow = D2RL::Units::InvalidUnitId;
    CHECK(!UnitReads::ShrineType(Shrine, row));
    WorldResult = D2RL::World::Result::StaleHandle;
    CHECK(!UnitReads::ShrineType(Shrine, row));
    CHECK(Warnings == 1);

    // Object rows: no bank before the first player, the player's bank after, and the last one while
    // the player cannot be read (another thread).
    UnitReads::ObjectRows objects{};
    std::uint32_t subClass{};
    CHECK(!UnitReads::Objects(objects)); // nothing bound yet
    Tables.serviceSize = D2RL::DataTableServiceReadColumnFieldEnd - 1U;
    CHECK(!UnitReads::BindTables(&context));
    Tables.serviceSize = sizeof(Tables);
    CHECK(UnitReads::BindTables(&context));
    PlayerResult = D2RL::Units::Result::WrongThread;
    CHECK(!UnitReads::Objects(objects));
    PlayerResult = D2RL::Units::Result::Success;
    CHECK(UnitReads::Objects(objects) && objects.count == 600U);
    PlayerResult = D2RL::Units::Result::WrongThread;
    CHECK(UnitReads::Objects(objects) && objects.bank == D2RL::DataTables::Bank::Rotw);
    CHECK(UnitReads::ObjectSubClass(objects, 119U, subClass) && subClass == 0x40U);
    CHECK(UnitReads::ObjectSubClass(objects, 118U, subClass) && subClass == 0U);
    CHECK(UnitReads::ObjectSubClass(objects, 129U, subClass) && (subClass & 0x40U) == 0U); // TXT 128
    CHECK(!UnitReads::ObjectSubClass(objects, 600U, subClass));

    // Runes: only the rows with a letter, in item order, with the padding of the code removed.
    std::memcpy(ItemRows[4].data() + 0x80U, "gsr ", 4U);
    std::memcpy(ItemRows[7].data() + 0x80U, "r01 ", 4U);
    std::memcpy(ItemRows[8].data() + 0x80U, "r07b", 4U);
    std::vector<UnitReads::RuneRow> runes;
    CHECK(UnitReads::Runes(runes) && runes.size() == 2U);
    if (runes.size() == 2U) {
        CHECK(runes[0].code == "r01" && runes[0].name == "El Rune" && runes[0].classId == 7U);
        CHECK(runes[1].code == "r07b" && runes[1].name == "Tal Rune" && runes[1].classId == 8U);
    }
    // Another row layout, a code that finds another row, or tables still loading: no runes at all.
    ItemRowBytes = 452U;
    CHECK(!UnitReads::Runes(runes) && runes.empty());
    ItemRowBytes = 448U;
    FoundOffset = 1U;
    CHECK(!UnitReads::Runes(runes) && runes.empty());
    FoundOffset = 0U;
    TableResult = D2RL::DataTables::Result::Busy;
    CHECK(!UnitReads::Runes(runes) && runes.empty());
    TableResult = D2RL::DataTables::Result::Success;

    // Tables that are still loading pass by themselves; a refused column is logged once.
    TableResult = D2RL::DataTables::Result::Busy;
    CHECK(!UnitReads::Objects(objects));
    CHECK(Warnings == 1);
    TableResult = D2RL::DataTables::Result::Unsupported;
    CHECK(!UnitReads::Objects(objects));
    CHECK(!UnitReads::Objects(objects));
    CHECK(Warnings == 2);

    // A native unit: a handle, "not listed", or no answer.
    using UnitResult = D2RL::Units::Result;
    PlayerResult = UnitResult::Success;
    CHECK(UnitReads::HandleFromNative(&PlayerUnit) == std::optional{Player});
    CHECK(UnitReads::HandleFromNative(nullptr) == std::optional{D2RL::InvalidUnitHandle});
    CHECK(UnitReads::HandleFromNative(&UnlistedUnit) == std::optional{D2RL::InvalidUnitHandle});
    CHECK(UnitReads::IsLocalPlayer(&PlayerUnit) == std::optional{true});
    CHECK(UnitReads::IsLocalPlayer(&ItemUnit) == std::optional{false});
    CHECK(UnitReads::IsLocalPlayer(&UnlistedUnit) == std::optional{false});
    CHECK(UnitReads::IsLocalPlayer(nullptr) == std::optional{false});
    NativeResult = UnitResult::WrongThread;
    CHECK(!UnitReads::HandleFromNative(&PlayerUnit).has_value());
    CHECK(!UnitReads::IsLocalPlayer(&PlayerUnit).has_value());
    NativeResult = UnitResult::Success;
    for (const auto between : {UnitResult::NotFound, UnitResult::Unavailable}) { // two games
        PlayerResult = between;
        CHECK(UnitReads::IsLocalPlayer(&PlayerUnit) == std::optional{false});
    }
    PlayerResult = UnitResult::WrongThread;
    CHECK(!UnitReads::IsLocalPlayer(&PlayerUnit).has_value());
    PlayerResult = UnitResult::Success;

    // The difficulty: Normal is a value; a failed call and a number the game does not have are not.
    CHECK(UnitReads::Difficulty() == std::optional<std::uint8_t>{std::uint8_t{0U}});
    SessionDifficulty = 2U;
    CHECK(UnitReads::Difficulty() == std::optional<std::uint8_t>{std::uint8_t{2U}});
    SessionDifficulty = 3U;
    CHECK(!UnitReads::Difficulty().has_value());
    SessionDifficulty = 0U;
    SessionResult = UnitResult::Unavailable;
    CHECK(!UnitReads::Difficulty().has_value());
    SessionResult = UnitResult::Success;

    // The automap layer: a value, no layer, or tables that cannot answer yet.
    using UnitReads::ReadResult;
    using TableRead = D2RL::DataTables::Result;
    constexpr auto Rotw = D2RL::DataTables::Bank::Rotw;
    TableResult = TableRead::Success;
    Warnings = 0;
    CHECK(UnitReads::AutomapLayer(Rotw, 40, layer) == ReadResult::Value && layer == 40);
    CHECK(UnitReads::AutomapLayer(Rotw, 5, layer) == ReadResult::None);
    CHECK(UnitReads::AutomapLayer(Rotw, 0, layer) == ReadResult::None);
    CHECK(UnitReads::AutomapLayer(Rotw, -1, layer) == ReadResult::None);
    CHECK(UnitReads::AutomapLayer(Rotw, 150, layer) == ReadResult::None);
    LevelDefsEnd = TableRead::OutOfRange;
    CHECK(UnitReads::AutomapLayer(Rotw, 150, layer) == ReadResult::None);
    TableResult = TableRead::Busy;
    CHECK(UnitReads::AutomapLayer(Rotw, 40, layer) == ReadResult::NotReady);
    TableResult = TableRead::Unavailable;
    CHECK(UnitReads::AutomapLayer(Rotw, 40, layer) == ReadResult::NotReady);
    TableResult = TableRead::Success;
    CHECK(Warnings == 0);
    LayerResult = TableRead::NotFound; // the column, not the level
    CHECK(UnitReads::AutomapLayer(Rotw, 40, layer) == ReadResult::NotReady);
    CHECK(UnitReads::AutomapLayer(Rotw, 40, layer) == ReadResult::NotReady);
    CHECK(Warnings == 1);
    LayerResult = TableRead::Success;
    LayerValueResult = TableRead::Busy;
    CHECK(UnitReads::AutomapLayer(Rotw, 40, layer) == ReadResult::NotReady);
    LayerValueResult = TableRead::Success;
    RowBank = D2RL::DataTables::Bank::Lod; // the bank of the map, not the player's
    CHECK(UnitReads::AutomapLayer(RowBank, 41, layer) == ReadResult::Value && layer == 41);
    RowBank = Rotw;

    // The ground item: a loader without ItemService, or with one that is too old, is refused.
    using ItemRead = D2RL::Items::Result;
    ItemsPresent = false;
    CHECK(!UnitReads::BindItems(&context));
    CHECK(!UnitReads::ItemById(ItemUnitId).has_value());
    ItemsPresent = true;
    Items.serviceSize = D2RL::ItemServiceUnitReadsFieldEnd - 1U;
    CHECK(!UnitReads::BindItems(&context));
    Items.serviceSize = sizeof(Items);
    CHECK(UnitReads::BindItems(&context));
    Warnings = 0;
    auto item = UnitReads::ItemById(ItemUnitId);
    CHECK(item && item->handle == Item && item->onGround && item->identified);
    ItemMode = 0U;
    ItemFlags = 0U;
    item = UnitReads::ItemById(ItemUnitId);
    CHECK(item && item->handle == Item && !item->onGround && !item->identified);
    ItemMode = 3U;
    // Gone, whichever call notices it.
    item = UnitReads::ItemById(ItemUnitId + 1U);
    CHECK(item && item->handle == D2RL::InvalidUnitHandle);
    ItemUnitResult = UnitResult::StaleHandle;
    item = UnitReads::ItemById(ItemUnitId);
    CHECK(item && item->handle == D2RL::InvalidUnitHandle);
    ItemUnitResult = UnitResult::Success;
    ItemResult = ItemRead::NotFound;
    item = UnitReads::ItemById(ItemUnitId);
    CHECK(item && item->handle == D2RL::InvalidUnitHandle);
    CHECK(Warnings == 0);
    // Not readable, which is not "gone".
    ItemResult = ItemRead::WrongThread;
    CHECK(!UnitReads::ItemById(ItemUnitId).has_value());
    CHECK(!UnitReads::ItemById(ItemUnitId).has_value());
    CHECK(Warnings == 1);
    ItemResult = ItemRead::Success;
    IdentityResult = UnitResult::WrongThread;
    CHECK(!UnitReads::ItemById(ItemUnitId).has_value());
    IdentityResult = UnitResult::Success;
    ItemUnitResult = UnitResult::WrongThread;
    CHECK(!UnitReads::ItemById(ItemUnitId).has_value());
    ItemUnitResult = UnitResult::Success;

    // The tooltip: the text as it is, up to 8192 bytes.
    Warnings = 0;
    TooltipText = "Level 5\n\xEE\x81\xBE" "4Shako";
    CHECK(UnitReads::ItemTooltip(Item, tooltip) && tooltip == TooltipText);
    CHECK(!UnitReads::ItemTooltip(D2RL::InvalidUnitHandle, tooltip) && tooltip.empty());
    TooltipText.assign(8192U, 'a');
    CHECK(UnitReads::ItemTooltip(Item, tooltip) && tooltip.size() == 8192U);
    ItemResult = ItemRead::StaleHandle;
    CHECK(!UnitReads::ItemTooltip(Item, tooltip) && tooltip.empty());
    ItemResult = ItemRead::Success;
    CHECK(Warnings == 0);
    TooltipText.assign(8193U, 'a');
    CHECK(!UnitReads::ItemTooltip(Item, tooltip) && tooltip.empty());
    CHECK(!UnitReads::ItemTooltip(Item, tooltip));
    CHECK(Warnings == 1);

    if (Failures == 0) std::puts("unit reads: PASS");
    return Failures == 0 ? 0 : 1;
}
