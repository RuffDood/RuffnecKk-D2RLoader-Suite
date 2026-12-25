// Terror Zone Chests: in a terrorized Hell zone, act chests roll the last act's treasure class, so every rune can drop.
//
// D2R rolls a chest from its own act's class ("Act 1 (H) Chest A" to "Act 5 (H) Chest C"). A Terror Zone raises the item
// level but not the class. In the game's own tables each act's runes stop at their own tier: Act 1 at Vex, Act 5 at Zod.
//
// A treasure roll listener swaps the class before the roll. The plugin holds no odds: it looks the class up by name in the
// running game's TreasureClassEx and uses that row's Picks, so each mod keeps its own. Only the 15 Hell act chest classes
// are swapped. Normal, Nightmare and quest chests, and chests with their own loot table, keep theirs. It installs no hook.
#include "terror_zone_signature.hpp"

#include <D2RLPlugin/api.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

#define TERROR_ZONE_CHESTS_VERSION "1.0.0"

namespace RuffnecKk::TerrorZoneChests {
namespace {

namespace dt = D2RL::DataTables;
namespace World = D2RL::World;

constexpr const char* HellChests[] = {
    "Act 1 (H) Chest A", "Act 1 (H) Chest B", "Act 1 (H) Chest C", "Act 2 (H) Chest A", "Act 2 (H) Chest B",
    "Act 2 (H) Chest C", "Act 3 (H) Chest A", "Act 3 (H) Chest B", "Act 3 (H) Chest C", "Act 4 (H) Chest A",
    "Act 4 (H) Chest B", "Act 4 (H) Chest C", "Act 5 (H) Chest A", "Act 5 (H) Chest B", "Act 5 (H) Chest C"};
constexpr const char* TerrorChest = "Act 5 (H) Chest C";
// Compiled treasure class row. FindClass checks the size, so a changed layout leaves chests alone.
constexpr std::uint32_t ClassRowSize = 0x150;
constexpr std::uint32_t PicksOffset = 0x18;

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-terror-zone-chests",
    .name = "Terror Zone Chests",
    .version = TERROR_ZONE_CHESTS_VERSION,
    .author = "RuffnecKk",
    .description = "Chests in terrorized Hell zones can drop every rune, up to Zod.",
    .flags = D2RL::PluginFlags::Server,
};

// Set at load. The logged flags are used on the host's game thread only.
struct State {
    const D2RL::PluginContext* context{};
    const D2RL::WorldService* world{};
    const D2RL::UnitService* units{};
    const D2RL::DataTableService* tables{};
    InTerrorZoneFn inTerrorZone{};
    World::ListenerHandle listener{};
    bool swapLogged{};
    bool unreadableLogged{};
    bool tablesLogged{};
    bool classLogged{};
    bool rowsChecked{};
};
State g{};

enum class Level { Info, Warning, Error };

void Log(Level level, const char* format, ...) noexcept {
    char message[320]{};
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    switch (level) {
    case Level::Info: g.context->LogInfo(message); break;
    case Level::Warning: g.context->LogWarn(message); break;
    case Level::Error: g.context->LogError(message); break;
    }
}

// True only the first time, so a reason is logged once and not on every chest.
auto First(bool& logged) noexcept -> bool {
    const bool first = !logged;
    logged = true;
    return first;
}

struct TerrorQuery {
    std::int32_t level;
    bool hasGame;     // out
    bool terrorized;  // out
};

void __cdecl ReadTerror(const D2RL::PluginContext*, D2RL::Native::Game* game, D2RL::Native::Unit*, void* user) noexcept {
    auto& query = *static_cast<TerrorQuery*>(user);
    query.hasGame = game != nullptr;
    query.terrorized = query.hasGame && g.inTerrorZone(game, query.level);
}

// NotFound also covers a row whose layout changed. Any other failure is about the tables, not about this row.
auto FindClass(dt::Bank bank, const char* name, dt::RowView& view) noexcept -> dt::Result {
    view = {.structSize = dt::RowViewSize};
    const auto found = g.tables->findRowByName(g.context, bank, dt::TableId::TreasureClasses, name, &view);
    return found == dt::Result::Success && (view.row == nullptr || view.rowSize != ClassRowSize) ? dt::Result::NotFound
                                                                                                 : found;
}

// A renamed or missing row only means that its chests are never swapped, so say which one.
void WarnAboutMissingRows(dt::Bank bank) noexcept {
    const char* firstMissing = nullptr;
    unsigned missing = 0;
    dt::RowView view{};
    for (const char* name : HellChests) {
        const auto found = FindClass(bank, name, view);
        if (found != dt::Result::Success && found != dt::Result::NotFound) {
            return;  // The tables cannot be read now; the next terrorized chest checks again.
        }
        if (found == dt::Result::NotFound) {
            firstMissing = firstMissing != nullptr ? firstMissing : name;
            ++missing;
        }
    }
    g.rowsChecked = true;
    if (missing != 0) {
        Log(Level::Warning,
            "This game's TreasureClassEx lacks %u of the 15 Hell chest rows, first '%s'. Chests that use other rows keep their "
            "own loot. Logged once.",
            missing, firstMissing);
    }
}

auto IsHellChest(dt::Bank bank, std::uint32_t treasureClass) noexcept -> bool {
    dt::RowView view{};
    for (const char* name : HellChests) {
        if (FindClass(bank, name, view) == dt::Result::Success && view.rowIndex == treasureClass) {
            return true;
        }
    }
    return false;
}

auto __cdecl OnTreasureRoll(const D2RL::PluginContext*, const World::TreasureRollEvent* event,
                            World::TreasureRollDecision* decision, void*) noexcept -> World::Result {
    if (event == nullptr || decision == nullptr || event->source != World::TreasureSource::Chest ||
        decision->action != World::TreasureRollAction::Native) {
        return World::Result::Success;
    }
    D2RL::Units::UnitInfo chest{.structSize = D2RL::Units::UnitInfoSize};
    TerrorQuery query{};
    auto read = g.units->getUnitInfo(g.context, event->unit, &chest);
    if (read == D2RL::Units::Result::Success) {
        query.level = static_cast<std::int32_t>(chest.levelId);
        read = query.level == 0 ? D2RL::Units::Result::NotFound
                                : g.units->withNativeUnit(g.context, event->unit, ReadTerror, &query);
        if (read == D2RL::Units::Result::Success && !query.hasGame) {
            read = D2RL::Units::Result::Unavailable;
        }
    }
    if (read != D2RL::Units::Result::Success) {
        if (First(g.unreadableLogged)) {
            Log(Level::Warning, "A chest could not be read (result %u), so it kept its own loot. Logged once.",
                static_cast<unsigned>(read));
        }
        return World::Result::Success;
    }
    if (!query.terrorized) {
        return World::Result::Success;
    }
    // Before the chest's own class: a missing target or a changed layout then says so instead of matching nothing.
    dt::RowView target{};
    const auto found = FindClass(chest.bank, TerrorChest, target);
    if (found != dt::Result::Success && found != dt::Result::NotFound) {
        if (First(g.tablesLogged)) {
            Log(Level::Warning, "TreasureClassEx could not be read (result %u), so a chest kept its own loot. Logged once.",
                static_cast<unsigned>(found));
        }
        return World::Result::Success;
    }
    if (found == dt::Result::NotFound) {
        if (First(g.classLogged)) {
            Log(Level::Warning,
                "This game's TreasureClassEx has no usable '%s' row, so terrorized chests keep their own loot. Logged once.",
                TerrorChest);
        }
        return World::Result::Success;
    }
    if (!g.rowsChecked) {
        WarnAboutMissingRows(chest.bank);
    }
    if (decision->treasureClass == target.rowIndex || !IsHellChest(chest.bank, decision->treasureClass)) {
        return World::Result::Success;
    }
    std::int32_t picks = 0;
    std::memcpy(&picks, static_cast<const std::uint8_t*>(target.row) + PicksOffset, sizeof(picks));
    if (First(g.swapLogged)) {
        Log(Level::Info, "Object %u in level %u, item level %u: treasure class %u (picks %d) -> %u (picks %d). Logged once.",
            chest.identity.classId, chest.levelId, event->itemLevel, decision->treasureClass, decision->picks,
            target.rowIndex, picks);
    }
    decision->treasureClass = target.rowIndex;
    decision->picks = picks;
    return World::Result::Success;
}

// Returns null when the rule is on, or the reason it is not.
auto Start() noexcept -> const char* {
    if (g.context->QueryService(&g.world) != D2RL::ServiceQueryResult::Success ||
        !D2RL::HasWorldServiceField(g.world, D2RL::WorldServiceRegisterTreasureRollListenerFieldEnd)) {
        return "this D2RLoader has no treasure roll listener; install D2RLoader 1.4.2 or later";
    }
    if (g.context->QueryService(&g.units) != D2RL::ServiceQueryResult::Success ||
        !D2RL::HasUnitServiceField(g.units, D2RL::UnitServiceGetUnitInfoFieldEnd) ||
        !D2RL::HasUnitServiceField(g.units, D2RL::UnitServiceWithNativeUnitFieldEnd)) {
        return "this D2RLoader's unit service is too old; install D2RLoader 1.4.2 or later";
    }
    if (g.context->QueryService(&g.tables) != D2RL::ServiceQueryResult::Success ||
        !D2RL::HasDataTableServiceField(g.tables, D2RL::DataTableServiceFindRowByNameFieldEnd)) {
        return "this D2RLoader's data table service is too old; install D2RLoader 1.4.2 or later";
    }
    g.inTerrorZone = FindInTerrorZone(g.context->exeBase);
    if (g.inTerrorZone == nullptr) {
        return "the game's Terror Zone test was not found; this game version needs a plugin update";
    }
    const World::TreasureRollListenerRegistration registration{
        .structSize = World::TreasureRollListenerRegistrationSize, .callback = OnTreasureRoll};
    if (g.world->registerTreasureRollListener(g.context, &registration, &g.listener) != World::Result::Success) {
        return "D2RLoader refused the treasure roll listener";
    }
    return nullptr;
}

}  // namespace
}  // namespace RuffnecKk::TerrorZoneChests

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
    return &RuffnecKk::TerrorZoneChests::Info;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
    using namespace RuffnecKk::TerrorZoneChests;
    if (!D2RL::HasContext(context)) {
        return false;
    }
    g = {.context = context};
    const char* const buildName = D2RL::GetBuildName(context);
    Log(Level::Info, "Observed D2R build-name=%s; validating native fingerprint.",
        buildName && buildName[0] != '\0' ? buildName : "unknown");
    if (const char* const reason = Start()) {
        Log(Level::Error, "Terror Zone Chests " TERROR_ZONE_CHESTS_VERSION " is off: %s.", reason);
        g = {};
        return false;
    }
    Log(Level::Info, "Terror Zone Chests " TERROR_ZONE_CHESTS_VERSION " by RuffnecKk is on.");
    return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
    using namespace RuffnecKk::TerrorZoneChests;
    if (g.context != nullptr && g.world != nullptr &&
        D2RL::HasWorldServiceField(g.world, D2RL::WorldServiceUnregisterTreasureRollListenerFieldEnd)) {
        (void)g.world->unregisterTreasureRollListener(g.context, g.listener);
    }
    g = {};
}
