// Item Durability 2.0.0: D2RLoader 1.4.2 and later, PluginSDK 0.6.0 services only.
//
// - Durability loss on a hit: D2RLoader runs its own copy of the game's function (0x441B10). Its durability loss
//   listener runs after the game's own roll and before the write; an amount of 0 stops the loss.
// - Impale: the skill has its own roll and its own write (0x5590C0), which raise no durability loss event. A function
//   wrap makes the same resistance roll first and leaves the function out when the item resists.
// - Ethereal maximum: a site hook right after the game reads the normal maximum changes the value that the game then
//   halves and adds one to.
// - Bows and crossbows: a function wrap edits the item tables right after the game compiles them.
#include "policy.hpp"

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/item.h>
#include <D2RLPlugin/item_interactions.h>
#include <D2RLPlugin/mutations.h>
#include <D2RLPlugin/units.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace RuffnecKk::ItemDurability {
namespace {

namespace Interactions = D2RL::ItemInteractions;
namespace Items = D2RL::Items;
namespace Mutations = D2RL::Mutations;
using NativeGame = D2RL::Native::Game;
using NativeUnit = D2RL::Native::Unit;

constexpr std::size_t MaximumConfigBytes = 65'536;

constexpr std::uint64_t SkillDurabilityLossRva = 0x5590C0;
constexpr std::uint64_t EtherealMaximumRva = 0x44351F;
constexpr std::uint64_t CompileItemsTxtRva = 0x315FD0;
constexpr std::uint64_t GetDataTablesRva = 0x300A90;
constexpr std::size_t ItemsRecordsOffset = 0x15A0;
constexpr std::size_t ItemsCountOffset = 0x15A8;
constexpr std::size_t ItemTypesRecordsOffset = 0x1348;
constexpr std::size_t ItemTypesCountOffset = 0x1350;

// The code around each hook, never the bytes that a hook of another plugin may change: a wrap can share a function.
// Impale's call: game, unit, item, chance, and the amount on the stack.
constexpr std::uint64_t SkillLossCallRva = 0x55880B;
constexpr std::array<std::uint8_t, 21> SkillLossCall{
    0x44, 0x8B, 0xCB, 0x89, 0x44, 0x24, 0x20, 0x4D, 0x8B, 0xC5, 0x48,
    0x8B, 0xD7, 0x48, 0x8B, 0xCE, 0xE8, 0xA0, 0x08, 0x00, 0x00};
constexpr std::uint64_t SkillLossBodyRva = 0x5590D4;
constexpr std::array<std::uint8_t, 33> SkillLossBody{
    0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xE9, 0xBA, 0x2D, 0x00, 0x00, 0x00,
    0x49, 0x8B, 0xC8, 0x41, 0x8B, 0xF1, 0x49, 0x8B, 0xD8, 0xE8, 0xA3,
    0xA7, 0xE1, 0xFF, 0x85, 0xC0, 0x0F, 0x84, 0x3F, 0x01, 0x00, 0x00};
// cdq; xor r9d, r9d; sub eax, edx. The rest of the half plus one follows.
constexpr std::array<std::uint8_t, 6> EtherealMaximumSite{
    0x99, 0x45, 0x33, 0xC9, 0x2B, 0xC2};
constexpr std::uint64_t EtherealMaximumTailRva = 0x443525;
constexpr std::array<std::uint8_t, 18> EtherealMaximumTail{
    0x48, 0x8B, 0xCF, 0xD1, 0xF8, 0x41, 0x8D, 0x51, 0x49,
    0x44, 0x8D, 0x40, 0x01, 0xE8, 0x09, 0x44, 0xEB, 0xFF};
constexpr std::uint64_t CompileItemsTxtBodyRva = 0x315FF0;
constexpr std::array<std::uint8_t, 14> CompileItemsTxtBody{
    0xB8, 0x40, 0x1A, 0x00, 0x00, 0xE8, 0xE6,
    0xB0, 0xFB, 0x00, 0x48, 0x2B, 0xE0, 0x48};
constexpr std::array<std::uint8_t, 16> GetDataTablesEntry{
    0x48, 0x83, 0xEC, 0x28, 0x0F, 0xB6, 0xC1, 0x48,
    0x89, 0x44, 0x24, 0x38, 0x48, 0x83, 0xF8, 0x04};

using SkillDurabilityLossFn = void(__fastcall*)(
    NativeGame*, NativeUnit*, NativeUnit*, std::int32_t, std::int32_t) noexcept;
using CompileItemsTxtFn = void(__fastcall*)(std::uint8_t) noexcept;
using GetDataTablesFn = std::uint8_t*(__fastcall*)(std::uint8_t) noexcept;

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-item-durability",
    .name = "Item Durability",
    .version = "2.0.0",
    .author = "RuffnecKk",
    .description = "Controls durability loss, ethereal durability, and bow durability.",
    .flags = D2RL::PluginFlags::Shared | D2RL::PluginFlags::NativeHooks,
};

struct Services {
    const D2RL::ItemInteractionService* interactions{};
    const D2RL::ItemService* items{};
    const D2RL::MutationService* mutations{};
    const D2RL::UnitService* units{};
};

struct Counters {
    std::atomic<std::uint32_t> normal{};
    std::atomic<std::uint32_t> normalPrevented{};
    std::atomic<std::uint32_t> ethereal{};
    std::atomic<std::uint32_t> etherealPrevented{};
    std::atomic<std::uint32_t> impale{};
    std::atomic<std::uint32_t> impalePrevented{};
    std::atomic<std::uint32_t> etherealMaximums{};
    std::atomic<std::uint32_t> rangedRecords{};
    std::atomic<std::uint32_t> repairTypes{};
    std::atomic<std::uint32_t> failures{};
    std::atomic<std::uint32_t> messages{};

    void Reset() noexcept {
        for (auto* counter : {&normal, &normalPrevented, &ethereal, &etherealPrevented,
                 &impale, &impalePrevented, &etherealMaximums, &rangedRecords,
                 &repairTypes, &failures, &messages}) {
            counter->store(0, std::memory_order_relaxed);
        }
    }
};

const D2RL::PluginContext* Context{};
Services Sdk{};
Config Settings{};
Counters Count{};
SkillDurabilityLossFn NextSkillDurabilityLoss{};
CompileItemsTxtFn NextCompileItemsTxt{};
GetDataTablesFn GetDataTables{};

auto NeedsLoss() noexcept -> bool {
    return Settings.enabled && Settings.durabilityLossEnabled
        && (Settings.normalResistancePercent != 0 || Settings.etherealResistancePercent != 0);
}

auto NeedsEtherealMaximum() noexcept -> bool {
    return Settings.enabled
        && (Settings.forceMaximumDurability || Settings.etherealMaximumPercent != 50);
}

auto NeedsRanged() noexcept -> bool {
    return Settings.enabled && Settings.bowsAndCrossbowsHaveDurability;
}

void Diagnose(const char* message) noexcept {
    if (!Settings.diagnosticsEnabled) return;
    const auto ordinal = Count.messages.fetch_add(1, std::memory_order_relaxed) + 1;
    if (ordinal <= 8 || ordinal % 100 == 0) Context->LogInfo(message);
}

auto ReadItem(D2RL::UnitHandle item, Items::ItemInfo& info) noexcept -> bool {
    info = {};
    info.structSize = Items::ItemInfoSize;
    return Sdk.items->getItemInfoForUnit(Context, item, &info) == Items::Result::Success;
}

// One roll on the owner's seed. When a read or the roll fails, the item loses durability as the game decided.
auto Resists(D2RL::UnitHandle owner, const Items::ItemInfo& item) noexcept -> bool {
    const bool ethereal = (item.stateFlags & Items::ItemStateEthereal) != 0;
    const auto resistance = ethereal
        ? Settings.etherealResistancePercent
        : Settings.normalResistancePercent;
    ++(ethereal ? Count.ethereal : Count.normal);
    if (resistance == 0) return false;
    std::uint32_t roll{};
    if (Sdk.units->rollUnitRandom(Context, owner, 100, &roll) != D2RL::Units::Result::Success) {
        ++Count.failures;
        return false;
    }
    if (!PreventsLoss(resistance, roll)) return false;
    ++(ethereal ? Count.etherealPrevented : Count.normalPrevented);
    return true;
}

// Host game thread, after the game's roll for a hit and before the write. Arrows and thrown weapons are Quantity.
void __cdecl OnDurabilityLoss(
    const D2RL::PluginContext*,
    Interactions::DurabilityLossEvent* event,
    void*
) noexcept {
    if (event->kind != Interactions::DurabilityLossKind::Durability || event->amount == 0) return;
    Items::ItemInfo item{};
    if (!ReadItem(event->item, item)) {
        ++Count.failures;
        return;
    }
    if (Resists(event->owner, item)) {
        event->amount = 0;
        Diagnose("Item Durability: prevented a durability loss from a hit.");
    }
}

// The game calls this for every Impale hit, before its own chance roll. A stack loses quantity here, not durability.
void __fastcall SkillDurabilityLoss(
    NativeGame* game,
    NativeUnit* unit,
    NativeUnit* item,
    std::int32_t chance,
    std::int32_t amount
) noexcept {
    if (unit != nullptr && item != nullptr) {
        D2RL::UnitHandle owner{D2RL::InvalidUnitHandle};
        D2RL::UnitHandle weapon{D2RL::InvalidUnitHandle};
        Items::ItemInfo info{};
        if (Sdk.units->handleFromNative(Context, unit, &owner) != D2RL::Units::Result::Success
            || Sdk.units->handleFromNative(Context, item, &weapon) != D2RL::Units::Result::Success
            || !ReadItem(weapon, info)) {
            ++Count.failures;
        } else if ((info.traits & Items::ItemTraitStackable) == 0) {
            ++Count.impale;
            if (Resists(owner, info)) {
                ++Count.impalePrevented;
                Diagnose("Item Durability: an Impale hit skipped its durability roll.");
                return;
            }
        }
    }
    NextSkillDurabilityLoss(game, unit, item, chance, amount);
}

// eax holds the normal maximum. The game then writes eax / 2 + 1 as the ethereal maximum.
void __cdecl OnEtherealMaximum(Mutations::SiteContext* site, void*) noexcept {
    const auto normal = static_cast<std::int32_t>(static_cast<std::uint32_t>(site->rax));
    if (normal <= 0) return;
    const auto encoded = Settings.forceMaximumDurability
        ? EncodeEtherealMaximumTarget(255)
        : EncodeForVanillaEtherealHalving(normal, Settings.etherealMaximumPercent);
    site->rax = static_cast<std::uint32_t>(encoded);
    ++Count.etherealMaximums;
}

void __fastcall CompileItemsTxt(std::uint8_t bank) noexcept {
    NextCompileItemsTxt(bank);
    auto* tables = GetDataTables(bank);
    RangedTableMutationResult result{};
    if (tables != nullptr) {
        result = ApplyRangedDurabilityToCompiledTables(
            *reinterpret_cast<std::uint8_t**>(tables + ItemsRecordsOffset),
            *reinterpret_cast<const std::uint64_t*>(tables + ItemsCountOffset),
            *reinterpret_cast<std::uint8_t**>(tables + ItemTypesRecordsOffset),
            *reinterpret_cast<const std::uint64_t*>(tables + ItemTypesCountOffset));
    }
    if (!result.valid) {
        ++Count.failures;
        Context->LogError("Item Durability: the item tables could not be read. Bows keep no durability.");
        return;
    }
    Count.rangedRecords += static_cast<std::uint32_t>(result.itemRecordsUpdated);
    Count.repairTypes += static_cast<std::uint32_t>(result.itemTypesUpdated);
}

auto __cdecl Status(
    D2R::Game::Client*,
    const D2RL::ConsoleCommandContext* command,
    void*
) noexcept -> D2RL::ConsoleCommandResult {
    char maximum[24]{};
    std::snprintf(maximum, sizeof(maximum), Settings.forceMaximumDurability ? "%u points" : "%u%%",
        Settings.forceMaximumDurability ? 255U : Settings.etherealMaximumPercent);
    char message[640]{};
    std::snprintf(message, sizeof(message),
        "Item Durability 2.0.0: %s; loss resistance %s, normal %u%%, ethereal %u%%; "
        "normal losses %u (prevented %u); ethereal losses %u (prevented %u); "
        "Impale hits among them %u (prevented %u); ethereal maximum %s, items made %u; "
        "bows and crossbows %s, records %u, repair types %u; failures %u.",
        Settings.enabled ? "active" : "disabled",
        NeedsLoss() ? "on" : "off",
        Settings.normalResistancePercent, Settings.etherealResistancePercent,
        Count.normal.load(), Count.normalPrevented.load(),
        Count.ethereal.load(), Count.etherealPrevented.load(),
        Count.impale.load(), Count.impalePrevented.load(),
        maximum, Count.etherealMaximums.load(),
        NeedsRanged() ? "on" : "off",
        Count.rangedRecords.load(), Count.repairTypes.load(), Count.failures.load());
    command->plugin->WriteConsoleMessage(message);
    Context->LogInfo(message);  // so that a player can send the log
    return D2RL::ConsoleCommandResult::Handled;
}

template<class Service>
auto Query(
    const Service*& service,
    bool (*hasField)(const Service*, std::uint32_t) noexcept,
    std::uint32_t fieldEnd
) noexcept -> bool {
    return Context->QueryService(&service) == D2RL::ServiceQueryResult::Success
        && hasField(service, fieldEnd);
}

auto QueryServices() noexcept -> bool {
    return Query(Sdk.interactions, D2RL::HasItemInteractionServiceField,
               D2RL::ItemInteractionServiceDurabilityLossFieldEnd)
        && Query(Sdk.items, D2RL::HasItemServiceField, D2RL::ItemServiceUnitReadsFieldEnd)
        && Query(Sdk.mutations, D2RL::HasMutationServiceField,
            D2RL::MutationServiceRevertTransactionFieldEnd)
        && Query(Sdk.units, D2RL::HasUnitServiceField, D2RL::UnitServiceRollUnitRandomFieldEnd);
}

template<std::size_t Size>
auto Matches(std::uint64_t rva, const std::array<std::uint8_t, Size>& bytes) noexcept -> bool {
    return Context->CheckExpectedBytes(rva, bytes.data(), static_cast<std::uint32_t>(Size));
}

// The complete fail-closed fingerprint: one byte that differs stops the load.
auto GameCodeMatches() noexcept -> bool {
    return (!NeedsLoss()
               || (Matches(SkillLossCallRva, SkillLossCall)
                   && Matches(SkillLossBodyRva, SkillLossBody)))
        && (!NeedsEtherealMaximum() || Matches(EtherealMaximumTailRva, EtherealMaximumTail))
        && (!NeedsRanged()
            || (Matches(CompileItemsTxtBodyRva, CompileItemsTxtBody)
                && Matches(GetDataTablesRva, GetDataTablesEntry)));
}

auto StageWrap(
    Mutations::TransactionHandle transaction,
    std::uint64_t rva,
    void* wrapper,
    Mutations::OperationHandle& operation
) noexcept -> bool {
    Mutations::FunctionWrapRequest request{};
    request.structSize = Mutations::FunctionWrapRequestSize;
    request.functionRva = rva;
    request.wrapper = wrapper;
    return Sdk.mutations->stageFunctionWrap(Context, transaction, &request, &operation)
        == Mutations::Result::Success;
}

template<class Function>
auto ReadNext(
    Mutations::TransactionHandle transaction,
    Mutations::OperationHandle operation,
    Function& next
) noexcept -> bool {
    void* address{};
    if (Sdk.mutations->getFunctionWrapNext(Context, transaction, operation, &address)
            != Mutations::Result::Success
        || address == nullptr) {
        return false;
    }
    next = reinterpret_cast<Function>(address);
    return true;
}

// All hooks go in together or not at all.
auto InstallHooks() noexcept -> bool {
    if (!NeedsLoss() && !NeedsEtherealMaximum() && !NeedsRanged()) return true;

    Mutations::TransactionHandle transaction{Mutations::InvalidTransactionHandle};
    if (Sdk.mutations->beginTransaction(Context, &transaction) != Mutations::Result::Success) {
        Context->LogError("Item Durability: D2RLoader refused to start the game changes.");
        return false;
    }

    Mutations::OperationHandle skillLoss{};
    Mutations::OperationHandle compile{};
    Mutations::OperationHandle site{};
    bool staged = true;
    if (NeedsLoss()) {
        staged = StageWrap(transaction, SkillDurabilityLossRva,
            reinterpret_cast<void*>(&SkillDurabilityLoss), skillLoss);
    }
    if (staged && NeedsRanged()) {
        staged = StageWrap(transaction, CompileItemsTxtRva,
            reinterpret_cast<void*>(&CompileItemsTxt), compile);
    }
    if (staged && NeedsEtherealMaximum()) {
        Mutations::SiteHookRequest request{};
        request.structSize = Mutations::SiteHookRequestSize;
        request.rva = EtherealMaximumRva;
        request.expectedBytes = EtherealMaximumSite.data();
        request.expectedSize = static_cast<std::uint32_t>(EtherealMaximumSite.size());
        request.callback = OnEtherealMaximum;
        staged = Sdk.mutations->stageSiteHook(Context, transaction, &request, &site)
            == Mutations::Result::Success;
    }

    Mutations::CommitResult commit{};
    commit.structSize = Mutations::CommitResultSize;
    if (!staged
        || Sdk.mutations->commit(Context, transaction, &commit) != Mutations::Result::Success) {
        (void)Sdk.mutations->cancelTransaction(Context, transaction);
        char message[224]{};
        std::snprintf(message, sizeof(message),
            "Item Durability: D2RLoader refused the game changes (%s, reason %u%s%.63s).",
            staged ? "commit" : "staging", static_cast<unsigned>(commit.failureReason),
            commit.ownerPluginId[0] != '\0' ? ", changed by " : "", commit.ownerPluginId);
        Context->LogError(message);
        return false;
    }
    if ((NeedsLoss() && !ReadNext(transaction, skillLoss, NextSkillDurabilityLoss))
        || (NeedsRanged() && !ReadNext(transaction, compile, NextCompileItemsTxt))) {
        (void)Sdk.mutations->revertTransaction(Context, transaction);
        Context->LogError("Item Durability: D2RLoader did not give the game function to continue with.");
        return false;
    }
    return true;
}

auto Listen() noexcept -> bool {
    if (!NeedsLoss()) return true;
    Interactions::DurabilityLossListener listener{};
    listener.structSize = Interactions::DurabilityLossListenerSize;
    listener.callback = OnDurabilityLoss;
    Interactions::ListenerHandle handle{};
    if (Sdk.interactions->registerDurabilityLossListener(Context, &listener, &handle)
        == Interactions::Result::Success) {
        return true;
    }
    Context->LogError("Item Durability: D2RLoader refused the durability loss listener.");
    return false;
}

auto ReadConfiguration() -> bool {
    std::string text(MaximumConfigBytes, '\0');
    if (!Context->ReadConfig(text.data(), static_cast<std::uint32_t>(text.size()))) {
        Context->LogError("Item Durability: the settings file could not be read.");
        return false;
    }
    std::string error;
    if (!ParseConfig(std::string_view(text.c_str()), Settings, error)) {
        Context->LogError(("Item Durability: invalid settings file (" + error + ").").c_str());
        return false;
    }
    return true;
}

auto Load(const D2RL::PluginContext* context) -> bool {
    Context = context;
    Sdk = {};
    Settings = {};
    Count.Reset();
    NextSkillDurabilityLoss = nullptr;
    NextCompileItemsTxt = nullptr;

    if (!ReadConfiguration()) return false;
    if (Settings.enabled) {
        if (!QueryServices()) {
            context->LogError("Item Durability: this D2RLoader is too old. Update to 1.4.2 or later.");
            return false;
        }
        if (!GameCodeMatches()) {
            context->LogError("Item Durability: this game version is not supported. Nothing was changed.");
            return false;
        }
        GetDataTables = reinterpret_cast<GetDataTablesFn>(context->exeBase + GetDataTablesRva);
        // The listener goes first: when it is refused, no game code has changed.
        if (!Listen() || !InstallHooks()) return false;
    }

    D2RL::ConsoleCommandRegistration command{};
    command.name = "item-durability";
    command.description = "Show the item durability settings and counters.";
    command.callback = Status;
    if (!context->RegisterConsoleCommand(command)) {
        context->LogWarn("Item Durability: the status command could not be registered.");
    }

    const char* build = D2RL::GetBuildName(context);
    char message[320]{};
    std::snprintf(message, sizeof(message),
        "Item Durability 2.0.0 by RuffnecKk is %s: loss resistance %s, Impale %s, "
        "ethereal maximum %s, bows and crossbows %s (D2R build %s).",
        Settings.enabled ? "active" : "disabled in its settings file",
        NeedsLoss() ? "on" : "off", NeedsLoss() ? "on" : "off",
        NeedsEtherealMaximum() ? "changed" : "unchanged",
        NeedsRanged() ? "on" : "off",
        build != nullptr && build[0] != '\0' ? build : "unknown");
    context->LogInfo(message);
    return true;
}

} // namespace
} // namespace RuffnecKk::ItemDurability

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
    return &RuffnecKk::ItemDurability::Info;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(
    const D2RL::PluginContext* context
) noexcept -> bool {
    return D2RL::HasContext(context) && RuffnecKk::ItemDurability::Load(context);
}

// D2RLoader removes the listener, the wraps and the site hook.
D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {}
