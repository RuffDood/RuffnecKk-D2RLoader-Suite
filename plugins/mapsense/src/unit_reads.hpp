#pragma once

// Unit, item, stat, table, quest and shrine reads through D2RLoader's UnitService, ItemService,
// StatService, DataTableService and WorldService. Every call reads the client copy on the UI
// thread and the host copy on the host game thread; on any other thread it fails and reads
// nothing. MapSense calls them from the automap pass, the reveal and navigation refresh and the
// ground item labels (UI), and from the host frame callback of the missile markers (game thread).

#include <D2RLPlugin/api.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace RuffnecKk::MapSense {

struct ClientPoint final {
    std::int32_t x{};
    std::int32_t y{};
};

namespace Detail {

// The game's own rule for a unit's client position (D2MOO PATH_UpdateClientCoords): 16.16
// subtiles to 1/32 subtile, then x = (sx - sy) / 2 and y = (sx + sy) / 4. For a whole subtile
// this is x = 16 (sx - sy), y = 8 (sx + sy), the position of an object.
[[nodiscard]] constexpr auto ClientFromPreciseSubtile(
        std::uint32_t preciseX,
        std::uint32_t preciseY) noexcept -> ClientPoint {
    const auto x = static_cast<std::int32_t>(preciseX >> 11U);
    const auto y = static_cast<std::int32_t>(preciseY >> 11U);
    return {.x = (x - y) >> 1, .y = (x + y) >> 2}; // the game shifts, so negatives round down
}

} // namespace Detail

// The MonStats.txt columns that decide whether a class can be an enemy marker.
struct MonsterClassFlags final {
    bool killable{};
    bool npc{};
    bool interact{};
    bool inTown{};
};

namespace UnitReads {

// Finds UnitService. False when it lacks a call MapSense needs.
[[nodiscard]] auto Bind(const D2RL::PluginContext* context) noexcept -> bool;
// Finds DataTableService, which the automap layers (Reveal Map and labels), the monster markers,
// the waypoint labels and the rune list need.
[[nodiscard]] auto BindTables(const D2RL::PluginContext* context) noexcept -> bool;
// Finds StatService and DataTableService for the monster markers.
[[nodiscard]] auto BindMonsters(const D2RL::PluginContext* context) noexcept -> bool;
// Finds WorldService, which the correct Tal Rasha tomb and the shrine labels need.
[[nodiscard]] auto BindWorld(const D2RL::PluginContext* context) noexcept -> bool;
// Finds ItemService for the ground item tooltip. Bind must have found UnitService.
[[nodiscard]] auto BindItems(const D2RL::PluginContext* context) noexcept -> bool;

[[nodiscard]] auto LocalPlayer(D2RL::Units::UnitInfo& info) noexcept -> bool;
// The handle of a native unit that the game just gave to MapSense: InvalidUnitHandle for no unit
// or a unit D2RLoader does not list. No value means the service could not answer.
[[nodiscard]] auto HandleFromNative(const void* unit) noexcept -> std::optional<D2RL::UnitHandle>;
// Whether a native unit is the local player; false also when there is no local player. No value
// means the service could not answer.
[[nodiscard]] auto IsLocalPlayer(const void* unit) noexcept -> std::optional<bool>;
// The difficulty of the current game: 0 Normal, 1 Nightmare, 2 Hell. No value means it could not
// be read.
[[nodiscard]] auto Difficulty() noexcept -> std::optional<std::uint8_t>;
[[nodiscard]] auto Info(D2RL::UnitHandle unit, D2RL::Units::UnitInfo& info) noexcept -> bool;
[[nodiscard]] auto InfoFromNative(const void* unit, D2RL::Units::UnitInfo& info) noexcept -> bool;
[[nodiscard]] auto Handle(const D2RL::Lifecycle::UnitIdentity& identity) noexcept -> D2RL::UnitHandle;
// Calls callback for every unit of the kinds. False when the walk did not run.
[[nodiscard]] auto ForEach(
    std::uint32_t kindMask, D2RL::Units::UnitCallback callback, void* userData) noexcept -> bool;
// Calls callback once with the native unit, which is valid only during the call.
[[nodiscard]] auto WithNative(
    D2RL::UnitHandle unit, D2RL::Units::NativeUnitCallback callback, void* userData) noexcept -> bool;

[[nodiscard]] auto Monster(D2RL::UnitHandle unit, D2RL::Units::MonsterInfo& info) noexcept -> bool;
[[nodiscard]] auto Stat(
    D2RL::UnitHandle unit, std::uint32_t statId, std::int32_t& value) noexcept -> bool;
// The alignment as the game's GetUnitAlignment gives it: the alignment stat (172) of the
// alignment state (105), or 0 (evil) when the unit does not have that state.
[[nodiscard]] auto Alignment(D2RL::UnitHandle unit, std::int32_t& value) noexcept -> bool;
// UI thread only: it keeps the flags of each class until the tables or their bank change.
[[nodiscard]] auto MonsterClass(
    D2RL::DataTables::Bank bank, std::uint32_t classId, MonsterClassFlags& flags) noexcept -> bool;

// The Objects.txt rows of the local player's data bank. False when they cannot be read.
struct ObjectRows final {
    D2RL::DataTables::Bank bank{};
    std::uint32_t count{};
    D2RL::DataTables::ColumnInfo subClass{};
};
[[nodiscard]] auto Objects(ObjectRows& rows) noexcept -> bool;
[[nodiscard]] auto ObjectSubClass(
    const ObjectRows& rows, std::uint32_t classId, std::uint32_t& subClass) noexcept -> bool;

// The outcome of a read that can also have no value.
enum class ReadResult : std::uint8_t {
    Value,
    None,     // the game has no value
    NotReady, // the service could not answer; a later call can
};
// The automap layer of a level, from the LevelDefs table. The bank is the data context that the
// game generated the map with.
[[nodiscard]] auto AutomapLayer(
    D2RL::DataTables::Bank bank, std::int32_t levelId, std::int32_t& layer) noexcept -> ReadResult;

// What the ground item tooltip checks. An item that no longer exists has InvalidUnitHandle.
struct ItemState final {
    D2RL::UnitHandle handle{};
    bool onGround{};
    bool identified{};
};
// No value means a service could not answer; it never means that the item is gone.
[[nodiscard]] auto ItemById(std::uint32_t unitId) noexcept -> std::optional<ItemState>;
// The game's tooltip text of an item, UTF-8, as the service gives it. UI thread only.
[[nodiscard]] auto ItemTooltip(D2RL::UnitHandle item, std::string& text) noexcept -> bool;

// A rune of the loaded tables: its item code, its table name and its row in the item table.
struct RuneRow final {
    std::string code{};
    std::string name{};
    std::uint32_t classId{};
};
// Every rune, in item table order. False when the tables cannot be read; runes is then empty.
[[nodiscard]] auto Runes(std::vector<RuneRow>& runes) noexcept -> bool;

// One bit of the local player's quest record. No value means the record could not be read yet; it
// never means that the bit is clear.
[[nodiscard]] auto LocalQuestFlag(std::uint32_t questState, std::uint32_t bit) noexcept
    -> std::optional<bool>;
// The Shrines.txt row of a shrine object. False when it has none or could not be read.
[[nodiscard]] auto ShrineType(D2RL::UnitHandle object, std::uint32_t& shrineType) noexcept -> bool;

} // namespace UnitReads
} // namespace RuffnecKk::MapSense
