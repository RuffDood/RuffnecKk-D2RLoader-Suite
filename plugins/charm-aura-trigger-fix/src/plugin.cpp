// Charm Aura Trigger Fix 1.8.0: D2RLoader 1.4.2 and later, PluginSDK 0.6.0 services only.
//
// The game removes every item aura when a player dies. Worn items start theirs again when the corpse is picked up. A
// charm stays in the inventory, so nothing starts its aura again. After the loader's resurrect notice, each carried item
// whose aura the player gets is moved onto the cell it is in, and the game starts the aura at the item's own level.
#include "config.hpp"

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/combat.h>
#include <D2RLPlugin/inventory.h>
#include <D2RLPlugin/item.h>
#include <D2RLPlugin/lifecycle_events.h>
#include <D2RLPlugin/skills.h>
#include <D2RLPlugin/stats.h>
#include <D2RLPlugin/threads.h>
#include <D2RLPlugin/units.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace RuffnecKk::CharmAuraTriggerFix {
namespace {

namespace Items = D2RL::Items;
namespace Lifecycle = D2RL::Lifecycle;
namespace Skills = D2RL::Skills;
using D2RL::Combat::SkillHand;
using D2RL::Stats::ValueKind;

constexpr std::uint32_t ItemAuraStat = 151; // the layer is the skill, the value its level
constexpr std::uint32_t MaximumDiagnosticLogs = 8;
constexpr std::size_t MaximumConfigBytes = 65'536;

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-charm-aura-trigger-fix",
    .name = "Charm Aura Trigger Fix",
    .version = "1.8.0",
    .author = "RuffnecKk",
    .description = "Starts the auras of carried charms again after a death.",
    .flags = D2RL::PluginFlags::Shared,
};

struct Services {
    const D2RL::CombatService* combat{};
    const D2RL::InventoryService* inventory{};
    const D2RL::ItemService* items{};
    const D2RL::LifecycleService* lifecycle{};
    const D2RL::SkillService* skills{};
    const D2RL::StatService* stats{};
    const D2RL::ThreadService* threads{};
    const D2RL::UnitService* units{};
};

Services Sdk{};
Config Settings{};
std::atomic<std::uint32_t> Resurrects{};
std::atomic<std::uint32_t> RestartedCharms{};
std::atomic<std::uint32_t> FailedRestarts{};
std::atomic<std::uint32_t> RestoredSkills{};
std::atomic<std::uint32_t> FailedSkillRestores{};
std::atomic<std::uint32_t> DiagnosticLogs{};

struct Charm {
    D2RL::UnitHandle unit;
    std::uint32_t x;
    std::uint32_t y;
};

struct Search {
    D2RL::UnitHandle player{};
    std::vector<Charm> charms{};
    bool active{};
};

// An aura that the player does not get belongs to an item that is not in use: a spare helm, or a charm outside a mod's
// charm zone.
auto __cdecl ReadAura(
    const D2RL::PluginContext* context,
    const D2RL::Stats::StatEntry* stat,
    void* data
) noexcept -> D2RL::Units::Visit {
    auto& search = *static_cast<Search*>(data);
    std::int32_t level{};
    if (stat->statId != ItemAuraStat || stat->value <= 0
        || Sdk.stats->readStat(context, search.player, ItemAuraStat, stat->layer,
               ValueKind::Effective, &level) != D2RL::Stats::Result::Success
        || level <= 0) {
        return D2RL::Units::Visit::Continue;
    }
    search.active = true;
    return D2RL::Units::Visit::Stop;
}

auto __cdecl ReadItem(
    const D2RL::PluginContext* context,
    const Items::ItemInfo* item,
    void* data
) noexcept -> D2RL::Inventory::IterationAction {
    auto& search = *static_cast<Search*>(data);
    search.active = false;
    (void)Sdk.stats->forEachStat(
        context, item->unit, ValueKind::Effective, ReadAura, data, nullptr);
    if (search.active && item->x >= 0 && item->y >= 0) {
        search.charms.push_back({item->unit, static_cast<std::uint32_t>(item->x),
            static_cast<std::uint32_t>(item->y)});
    }
    return D2RL::Inventory::IterationAction::Continue;
}

auto MoveInPlace(
    const D2RL::PluginContext* context,
    D2RL::PlayerHandle player,
    const Charm& charm
) noexcept -> bool {
    Items::ExistingItemOperation move{};
    move.structSize = Items::ExistingItemOperationSize;
    move.kind = Items::ExistingItemOperationKind::Move;
    if (Sdk.units->toItemHandle(context, charm.unit, &move.item)
        != D2RL::Units::Result::Success) {
        return false;
    }
    move.move.destination.structSize = Items::ItemDestinationSize;
    move.move.destination.container = Items::ItemContainer::Inventory;
    move.move.destination.placement = Items::Placement::Exact;
    move.move.destination.x = charm.x;
    move.move.destination.y = charm.y;

    Items::ExistingItemTransaction transaction{};
    transaction.structSize = Items::ExistingItemTransactionSize;
    transaction.player = player;
    transaction.operationCount = 1;
    transaction.operations = &move;
    Items::ExistingItemTransactionResult result{};
    result.structSize = Items::ExistingItemTransactionResultSize;
    return Sdk.items->executeExistingItemTransaction(context, &transaction, &result)
        == Items::Result::Success;
}

auto ReadHands(
    const D2RL::PluginContext* context,
    D2RL::UnitHandle player,
    Skills::ActiveSkills& hands
) noexcept -> bool {
    hands = {};
    hands.structSize = Skills::ActiveSkillsSize;
    return Sdk.skills->getActiveSkills(context, player, &hands)
        == D2RL::Units::Result::Success;
}

// A charm can also give the skill on a mouse button. Lifting the charm takes that skill off the button.
void RestoreHand(
    const D2RL::PluginContext* context,
    D2RL::UnitHandle player,
    SkillHand hand,
    const Skills::ActiveSkill& before,
    const Skills::ActiveSkill& after
) noexcept {
    if (before.skillId == Skills::NoSkill
        || (before.skillId == after.skillId && before.ownerItem == after.ownerItem)) {
        return;
    }
    const bool restored = Sdk.combat->setActiveSkill(
        context, player, hand, before.skillId, before.ownerItem)
        == D2RL::Combat::Result::Success;
    ++(restored ? RestoredSkills : FailedSkillRestores);
}

// Game thread, after the game's own resurrect is done.
void __cdecl Restart(const D2RL::PluginContext* context, void* data) noexcept {
    Search search{};
    search.player = reinterpret_cast<D2RL::UnitHandle>(data);
    D2RL::PlayerHandle player{D2RL::InvalidPlayerHandle};
    if (Sdk.units->toPlayerHandle(context, search.player, &player)
            != D2RL::Units::Result::Success
        || Sdk.inventory->forEachItemOfUnit(context, search.player,
               Items::ContainerBit(Items::ItemContainer::Inventory), ReadItem, &search, nullptr)
            != D2RL::Inventory::Result::Success) {
        ++FailedRestarts;
        context->LogWarn("Charm Aura Trigger Fix: the inventory could not be read after a restart in town.");
        return;
    }
    if (search.charms.empty()) return;

    Skills::ActiveSkills before{};
    const bool handsKnown = ReadHands(context, search.player, before);
    std::uint32_t restarted{};
    for (const Charm& charm : search.charms) {
        if (MoveInPlace(context, player, charm)) ++restarted;
    }
    const auto failed = static_cast<std::uint32_t>(search.charms.size()) - restarted;
    RestartedCharms += restarted;
    FailedRestarts += failed;

    Skills::ActiveSkills after{};
    if (handsKnown && ReadHands(context, search.player, after)) {
        RestoreHand(context, search.player, SkillHand::Left, before.left, after.left);
        RestoreHand(context, search.player, SkillHand::Right, before.right, after.right);
    }
    if (failed != 0) {
        context->LogWarn("Charm Aura Trigger Fix: a charm could not be restarted. Pick it up and put it back to start its aura.");
    }
    if (Settings.diagnosticsEnabled && DiagnosticLogs++ < MaximumDiagnosticLogs) {
        char message[160]{};
        std::snprintf(message, sizeof(message),
            "Charm Aura Trigger Fix: restarted %u aura charm(s) after a death, %u failed.",
            restarted, failed);
        context->LogInfo(message);
    }
}

// Host, for every player.
void __cdecl OnResurrect(
    const D2RL::PluginContext* context,
    const Lifecycle::HostPlayerEvent* event,
    void*
) noexcept {
    ++Resurrects;
    if (event->unit == D2RL::InvalidUnitHandle
        || Sdk.threads->runOnGameThread(
               context, Restart, reinterpret_cast<void*>(event->unit))
            != D2RL::Threads::Result::Success) {
        ++FailedRestarts;
    }
}

auto __cdecl Status(
    D2R::Game::Client*,
    const D2RL::ConsoleCommandContext* command,
    void*
) noexcept -> D2RL::ConsoleCommandResult {
    char message[320]{};
    std::snprintf(message, sizeof(message),
        "Charm Aura Trigger Fix 1.8.0: %s; restarts in town=%u; aura charms restarted=%u; "
        "failed=%u; mouse button skills restored=%u; not restored=%u.",
        Settings.enabled ? "active" : "disabled",
        Resurrects.load(), RestartedCharms.load(), FailedRestarts.load(),
        RestoredSkills.load(), FailedSkillRestores.load());
    command->plugin->WriteConsoleMessage(message);
    return D2RL::ConsoleCommandResult::Handled;
}

template<class Service>
auto Query(
    const D2RL::PluginContext* context,
    const Service*& service,
    bool (*hasField)(const Service*, std::uint32_t) noexcept,
    std::uint32_t fieldEnd
) noexcept -> bool {
    return context->QueryService(&service) == D2RL::ServiceQueryResult::Success
        && hasField(service, fieldEnd);
}

auto QueryServices(const D2RL::PluginContext* context) noexcept -> bool {
    return Query(context, Sdk.combat, D2RL::HasCombatServiceField,
               D2RL::CombatServiceSetActiveSkillFieldEnd)
        && Query(context, Sdk.inventory, D2RL::HasInventoryServiceField,
            D2RL::InventoryServiceUnitItemsFieldEnd)
        && Query(context, Sdk.items, D2RL::HasItemServiceField,
            D2RL::ItemServiceRequiredSize)
        && Query(context, Sdk.lifecycle, D2RL::HasLifecycleServiceField,
            D2RL::LifecycleServiceRegisterPlayerResurrectedListenerFieldEnd)
        && Query(context, Sdk.skills, D2RL::HasSkillServiceField,
            D2RL::SkillServiceGetActiveSkillsFieldEnd)
        && Query(context, Sdk.stats, D2RL::HasStatServiceField,
            D2RL::StatServiceForEachStatFieldEnd)
        && Query(context, Sdk.threads, D2RL::HasThreadServiceField,
            D2RL::ThreadServiceRequiredSize)
        && Query(context, Sdk.units, D2RL::HasUnitServiceField,
            D2RL::UnitServiceToItemHandleFieldEnd);
}

auto ReadConfiguration(const D2RL::PluginContext* context) -> bool {
    std::string text(MaximumConfigBytes, '\0');
    if (!context->ReadConfig(text.data(), static_cast<std::uint32_t>(text.size()))) {
        context->LogError("Charm Aura Trigger Fix: the settings file could not be read.");
        return false;
    }
    std::string error;
    if (!ParseConfig(std::string_view(text.c_str()), Settings, error)) {
        context->LogError(
            ("Charm Aura Trigger Fix: invalid settings file (" + error + ").").c_str());
        return false;
    }
    return true;
}

auto Load(const D2RL::PluginContext* context) -> bool {
    Sdk = {};
    Settings = {};
    if (!ReadConfiguration(context)) return false;
    if (Settings.enabled) {
        if (!QueryServices(context)) {
            context->LogError("Charm Aura Trigger Fix: this D2RLoader is too old. Update to 1.4.2 or later.");
            return false;
        }
        Lifecycle::HostPlayerListener listener{};
        listener.structSize = Lifecycle::HostPlayerListenerSize;
        listener.events = Lifecycle::HostEventBit(Lifecycle::HostEventKind::PlayerResurrected);
        listener.callback = OnResurrect;
        Lifecycle::ListenerHandle handle{Lifecycle::InvalidHandle};
        if (Sdk.lifecycle->registerPlayerResurrectedListener(context, &listener, &handle)
            != Lifecycle::Result::Success) {
            context->LogError("Charm Aura Trigger Fix: D2RLoader refused the resurrect listener.");
            return false;
        }
    }
    D2RL::ConsoleCommandRegistration command{};
    command.name = "charm-aura-trigger-fix";
    command.description = "Show how many charm auras were started again.";
    command.callback = Status;
    if (!context->RegisterConsoleCommand(command)) {
        context->LogWarn("Charm Aura Trigger Fix: the status command could not be registered.");
    }
    const char* build = D2RL::GetBuildName(context);
    char message[192]{};
    std::snprintf(message, sizeof(message),
        "Charm Aura Trigger Fix 1.8.0 by RuffnecKk is %s (D2R build %s).",
        Settings.enabled ? "active" : "disabled in its settings file",
        build != nullptr && build[0] != '\0' ? build : "unknown");
    context->LogInfo(message);
    return true;
}

} // namespace
} // namespace RuffnecKk::CharmAuraTriggerFix

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
    return &RuffnecKk::CharmAuraTriggerFix::Info;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(
    const D2RL::PluginContext* context
) noexcept -> bool {
    return D2RL::HasContext(context) && RuffnecKk::CharmAuraTriggerFix::Load(context);
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {}
