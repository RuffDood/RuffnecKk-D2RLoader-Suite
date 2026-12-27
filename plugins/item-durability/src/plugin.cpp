// Item Durability 2.0.1: D2RLoader 1.4.2 and later, PluginSDK 0.6.0 services only.
//
// - Durability loss on a hit: D2RLoader runs its own copy of the game's function (0x441B10). Its durability loss
//   listener runs after the game's own roll and before the write; an amount of 0 stops the loss.
// - Impale: the skill has its own roll and its own write (0x5590C0), which raise no durability loss event. A function
//   wrap makes the same resistance roll first and leaves the function out when the item resists.
// - When D2RLoader refuses a roll on the owner's seed, for a hit or Impale, the plugin uses a number of its own.
// - Ethereal maximum: a site hook right after the game reads the normal maximum changes the value that the game then
//   halves and adds one to.
// - Bows and crossbows: a function wrap edits the item tables right after the game compiles them.
//
// Each rule finds its own game code and installs on its own. A rule that cannot is off, with the reason in the log.
#include "policy.hpp"

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/item.h>
#include <D2RLPlugin/item_interactions.h>
#include <D2RLPlugin/mutations.h>
#include <D2RLPlugin/units.h>

#include <Windows.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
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

constexpr std::size_t ItemsRecordsOffset = 0x15A0;
constexpr std::size_t ItemsCountOffset = 0x15A8;
constexpr std::size_t ItemTypesRecordsOffset = 0x1348;
constexpr std::size_t ItemTypesCountOffset = 0x1350;

struct Pattern {
    const char* name;
    std::span<const std::int16_t> bytes;  // X matches any byte
};
constexpr std::int16_t X = -1;

// The hooked functions are matched after their first bytes, which a hook of another plugin may own: wraps share a
// function. Addresses in comments are those of D2R 3.2.92777.

// Impale's durability loss (0x5590C0), from its byte 0x14 to the test for an item with durability
constexpr std::uint64_t SkillLossBodyAt = 0x14;
constexpr std::int16_t SkillLossBodyBytes[]{0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xE9, 0xBA, 0x2D, 0x00, 0x00, 0x00, 0x49, 0x8B,
    0xC8, 0x41, 0x8B, 0xF1, 0x49, 0x8B, 0xD8, 0xE8, X, X, X, X, 0x85, 0xC0, 0x0F, 0x84};
constexpr Pattern SkillLossBody{"Impale durability loss", SkillLossBodyBytes};
// Its only call: chance in r9d, amount on the stack, item in r8, unit in rdx, game in rcx
constexpr std::uint64_t SkillLossCallAt = 16;
constexpr std::int16_t SkillLossCallBytes[]{0x44, 0x8B, 0xCB, 0x89, 0x44, 0x24, 0x20, 0x4D, 0x8B, 0xC5, 0x48, 0x8B, 0xD7,
    0x48, 0x8B, 0xCE, 0xE8, X, X, X, X};
constexpr Pattern SkillLossCall{"Impale durability call", SkillLossCallBytes};
// Read stat 0x49, the maximum durability; halve it and add one (site 0x44351F); write it back
constexpr std::uint64_t EtherealSiteAt = 15;
constexpr std::int16_t EtherealMaximumBytes[]{0x45, 0x33, 0xC0, 0x48, 0x8B, 0xCF, 0x41, 0x8D, 0x50, 0x49, 0xE8, X, X, X, X,
    0x99, 0x45, 0x33, 0xC9, 0x2B, 0xC2, 0x48, 0x8B, 0xCF, 0xD1, 0xF8, 0x41, 0x8D, 0x51, 0x49, 0x44, 0x8D, 0x40, 0x01,
    0xE8, X, X, X, X};
constexpr Pattern EtherealMaximumCode{"ethereal maximum", EtherealMaximumBytes};
constexpr std::array<std::uint8_t, 6> EtherealSite{0x99, 0x45, 0x33, 0xC9, 0x2B, 0xC2};
// The item table compiler (0x315FD0), from its byte 0x20 to its call that gets the tables of the bank in cl
constexpr std::uint64_t CompileBodyAt = 0x20;
constexpr std::uint64_t CompileTablesCallAt = 0x25;
constexpr std::int16_t CompileBodyBytes[]{0xB8, 0x40, 0x1A, 0x00, 0x00, 0xE8, X, X, X, X, 0x48, 0x2B, 0xE0, 0x48, 0x8B, 0x05,
    X, X, X, X, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0x30, 0x19, 0x00, 0x00, 0x0F, 0xB6, 0xF1, 0x88, 0x4C, 0x24, 0x40,
    0xE8, X, X, X, X, 0x4C, 0x8B, 0xE8};
constexpr Pattern CompileBody{"item table compiler", CompileBodyBytes};
// That function (0x300A90), from its byte 7: the bank must be below 4
constexpr std::uint64_t GetTablesBodyAt = 7;
constexpr std::array<std::uint8_t, 11> GetTablesBody{
    0x48, 0x89, 0x44, 0x24, 0x38, 0x48, 0x83, 0xF8, 0x04, 0x72, 0x19};

using SkillDurabilityLossFn = void(__fastcall*)(
    NativeGame*, NativeUnit*, NativeUnit*, std::int32_t, std::int32_t) noexcept;
using CompileItemsTxtFn = void(__fastcall*)(std::uint8_t) noexcept;
using GetDataTablesFn = std::uint8_t*(__fastcall*)(std::uint8_t) noexcept;

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-item-durability",
    .name = "Item Durability",
    .version = "2.0.1",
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
    std::atomic<std::uint32_t> refusedRolls{};
    std::atomic<std::uint32_t> lastRefusal{};

    void Reset() noexcept {
        for (auto* counter : {&normal, &normalPrevented, &ethereal, &etherealPrevented,
                 &impale, &impalePrevented, &etherealMaximums, &rangedRecords,
                 &repairTypes, &failures, &messages, &refusedRolls, &lastRefusal}) {
            counter->store(0, std::memory_order_relaxed);
        }
    }
};

// One player-visible rule: what the settings ask for and what came of it
struct Rule {
    const char* name;
    const char* state{"off"};
    char reason[192]{};
};

const D2RL::PluginContext* Context{};
Services Sdk{};
Rule HitLoss{"loss resistance on hits"};
Rule ImpaleLoss{"loss resistance for Impale"};
Rule EtherealMaximum{"ethereal maximum"};
Rule Bows{"bow and crossbow durability"};
Config Settings{};
Counters Count{};
std::atomic<std::uint64_t> OwnSeed{};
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

// A roll from 0 to 99 that leaves the game's seeds alone (splitmix64)
auto OwnRoll() noexcept -> std::uint32_t {
    auto value = OwnSeed.fetch_add(0x9E3779B97F4A7C15ULL, std::memory_order_relaxed) + 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return static_cast<std::uint32_t>((value ^ (value >> 31)) % 100);
}

// One roll on the owner's seed. When D2RLoader refuses it, for any reason, the plugin rolls on its own: only the host
// decides, so no peer needs the same number. Seen in My Reimagined: NotAuthoritative (9) for each Impale.
auto RollFor(D2RL::UnitHandle owner) noexcept -> std::uint32_t {
    std::uint32_t roll{};
    const auto result = Sdk.units->rollUnitRandom(Context, owner, 100, &roll);
    if (result == D2RL::Units::Result::Success) return roll;
    const auto code = static_cast<std::uint32_t>(result);
    if (Count.refusedRolls.fetch_add(1, std::memory_order_relaxed) == 0) {
        char message[160]{};
        std::snprintf(message, sizeof(message),
            "Item Durability: D2RLoader refused a roll (result %u). The plugin rolls on its own instead.",
            static_cast<unsigned>(code));
        Context->LogInfo(message);
    }
    Count.lastRefusal.store(code, std::memory_order_relaxed);
    return OwnRoll();
}

// 0% and 100% need no roll.
auto Resists(D2RL::UnitHandle owner, const Items::ItemInfo& item) noexcept -> bool {
    const bool ethereal = (item.stateFlags & Items::ItemStateEthereal) != 0;
    const auto resistance = ethereal
        ? Settings.etherealResistancePercent
        : Settings.normalResistancePercent;
    ++(ethereal ? Count.ethereal : Count.normal);
    if (resistance == 0) return false;
    if (resistance < 100 && !PreventsLoss(resistance, RollFor(owner))) return false;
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
    char message[160]{};
    std::snprintf(message, sizeof(message),
        "Item Durability: item tables of bank %u: %u bow and crossbow records and %u item types changed.",
        static_cast<unsigned>(bank), static_cast<unsigned>(result.itemRecordsUpdated),
        static_cast<unsigned>(result.itemTypesUpdated));
    Diagnose(message);
}

auto __cdecl Status(
    D2R::Game::Client*,
    const D2RL::ConsoleCommandContext* command,
    void*
) noexcept -> D2RL::ConsoleCommandResult {
    char maximum[24]{};
    std::snprintf(maximum, sizeof(maximum), Settings.forceMaximumDurability ? "%u points" : "%u%%",
        Settings.forceMaximumDurability ? 255U : Settings.etherealMaximumPercent);
    // One line per subject: D2RLoader's log cuts long lines. The log copy lets a player send it.
    const auto print = [&](const char* format, auto... args) {
        char message[384]{};
        std::snprintf(message, sizeof(message), format, args...);
        command->plugin->WriteConsoleMessage(message);
        Context->LogInfo(message);
    };
    print("Item Durability 2.0.1: %s, failures %u.", Settings.enabled ? "active" : "disabled", Count.failures.load());
    print("Loss resistance: normal %u%%, ethereal %u%%. On hits %s%s.",
        Settings.normalResistancePercent, Settings.etherealResistancePercent, HitLoss.state, HitLoss.reason);
    print("For Impale %s%s.", ImpaleLoss.state, ImpaleLoss.reason);
    print("Loss checks: normal items %u (prevented %u), ethereal items %u (prevented %u). "
          "Impale among them %u (prevented %u), before the game's own roll.",
        Count.normal.load(), Count.normalPrevented.load(), Count.ethereal.load(), Count.etherealPrevented.load(),
        Count.impale.load(), Count.impalePrevented.load());
    print("Rolls that D2RLoader refused and the plugin made: %u (last result %u).",
        Count.refusedRolls.load(), Count.lastRefusal.load());
    print("Ethereal maximum %s%s, set to %s, items made %u.",
        EtherealMaximum.state, EtherealMaximum.reason, maximum, Count.etherealMaximums.load());
    print("Bows and crossbows %s%s, records %u, repair types %u.",
        Bows.state, Bows.reason, Count.rangedRecords.load(), Count.repairTypes.load());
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

// The rule stays as in the game. The rest of the plugin runs.
template<class... Args>
void TurnOff(Rule& rule, const char* format, Args... args) noexcept {
    char reason[160]{};
    std::snprintf(reason, sizeof(reason), format, args...);
    rule.state = "off";
    std::snprintf(rule.reason, sizeof(rule.reason), " (%s)", reason);
    char message[288]{};
    std::snprintf(message, sizeof(message), "Item Durability: %s is off: %s.", rule.name, reason);
    Context->LogError(message);
}

// The RVA of the only match in the game's code. Otherwise the rule is off and the result is 0.
auto FindUnique(Rule& rule, const Pattern& pattern) noexcept -> std::uint64_t {
    const auto base = Context->exeBase;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<std::uint32_t>(dos->e_lfanew));
    const auto* section = IMAGE_FIRST_SECTION(nt);
    const auto bytes = pattern.bytes;
    std::uint64_t found{};
    unsigned matches{};
    for (std::uint16_t i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if ((section->Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0 || section->Misc.VirtualSize < bytes.size()) continue;
        const auto* begin = reinterpret_cast<const std::uint8_t*>(base + section->VirtualAddress);
        const auto* last = begin + section->Misc.VirtualSize - bytes.size();
        for (const auto* at = begin; at <= last; ++at) {
            at = static_cast<const std::uint8_t*>(std::memchr(at, bytes[0], static_cast<std::size_t>(last - at) + 1));
            if (at == nullptr) break;
            std::size_t n = 1;
            while (n < bytes.size() && (bytes[n] == X || bytes[n] == at[n])) ++n;
            if (n == bytes.size()) {
                found = reinterpret_cast<std::uintptr_t>(at) - base;
                ++matches;
            }
        }
    }
    if (matches == 1) return found;
    TurnOff(rule, "the game code for the %s was found %u times, one expected", pattern.name, matches);
    return 0;
}

// The target of the five-byte call at an RVA
auto CallTarget(std::uint64_t call) noexcept -> std::uint64_t {
    std::int32_t distance{};
    std::memcpy(&distance, reinterpret_cast<const void*>(Context->exeBase + call + 1), sizeof(distance));
    return call + 5 + static_cast<std::uint64_t>(static_cast<std::int64_t>(distance));
}

// One rule's hook, in a transaction of its own. False only when a failed hook could not be taken out again.
template<class Stage, class Function = void*>
auto Install(Rule& rule, Stage stage, Function* next = nullptr) noexcept -> bool {
    Mutations::TransactionHandle transaction{Mutations::InvalidTransactionHandle};
    auto result = Sdk.mutations->beginTransaction(Context, &transaction);
    if (result != Mutations::Result::Success) {
        TurnOff(rule, "D2RLoader refused to start the change (result %u)", static_cast<unsigned>(result));
        return true;
    }
    Mutations::OperationHandle operation{};
    result = stage(transaction, operation);
    if (result != Mutations::Result::Success) {
        (void)Sdk.mutations->cancelTransaction(Context, transaction);
        TurnOff(rule, "D2RLoader refused to prepare the change (result %u)", static_cast<unsigned>(result));
        return true;
    }
    Mutations::CommitResult commit{};
    commit.structSize = Mutations::CommitResultSize;
    result = Sdk.mutations->commit(Context, transaction, &commit);
    if (result != Mutations::Result::Success) {
        (void)Sdk.mutations->cancelTransaction(Context, transaction);
        TurnOff(rule, "D2RLoader refused the change (result %u, reason %u%s%.63s)",
            static_cast<unsigned>(result), static_cast<unsigned>(commit.failureReason),
            commit.ownerPluginId[0] != '\0' ? ", changed by " : "", commit.ownerPluginId);
        return result != Mutations::Result::RollbackFailed;
    }
    if (next != nullptr) {
        void* address{};
        result = Sdk.mutations->getFunctionWrapNext(Context, transaction, operation, &address);
        if (result != Mutations::Result::Success || address == nullptr) {
            const auto reverted = Sdk.mutations->revertTransaction(Context, transaction);
            TurnOff(rule, "D2RLoader did not give the function to continue with (result %u)",
                static_cast<unsigned>(result));
            return reverted == Mutations::Result::Success;
        }
        *next = reinterpret_cast<Function>(address);
    }
    rule.state = "on";
    return true;
}

template<class Function>
auto InstallWrap(Rule& rule, std::uint64_t rva, Function wrapper, Function& next) noexcept -> bool {
    return Install(rule, [&](Mutations::TransactionHandle transaction, Mutations::OperationHandle& operation) {
        Mutations::FunctionWrapRequest request{};
        request.structSize = Mutations::FunctionWrapRequestSize;
        request.functionRva = rva;
        request.wrapper = reinterpret_cast<void*>(wrapper);
        return Sdk.mutations->stageFunctionWrap(Context, transaction, &request, &operation);
    }, &next);
}

// Each rule checks its complete fail-closed fingerprint first: one byte that differs leaves that rule off.
auto InstallImpale() noexcept -> bool {
    const auto body = FindUnique(ImpaleLoss, SkillLossBody);
    if (body == 0) return true;
    const auto call = FindUnique(ImpaleLoss, SkillLossCall);
    if (call == 0) return true;
    const auto function = body - SkillLossBodyAt;
    if (CallTarget(call + SkillLossCallAt) != function) {
        TurnOff(ImpaleLoss, "the skill calls another function");
        return true;
    }
    return InstallWrap(ImpaleLoss, function, &SkillDurabilityLoss, NextSkillDurabilityLoss);
}

auto InstallEtherealMaximum() noexcept -> bool {
    const auto code = FindUnique(EtherealMaximum, EtherealMaximumCode);
    if (code == 0) return true;
    return Install(EtherealMaximum,
        [&](Mutations::TransactionHandle transaction, Mutations::OperationHandle& operation) {
            Mutations::SiteHookRequest request{};
            request.structSize = Mutations::SiteHookRequestSize;
            request.rva = code + EtherealSiteAt;
            request.expectedBytes = EtherealSite.data();
            request.expectedSize = static_cast<std::uint32_t>(EtherealSite.size());
            request.callback = OnEtherealMaximum;
            return Sdk.mutations->stageSiteHook(Context, transaction, &request, &operation);
        });
}

auto InstallBows() noexcept -> bool {
    const auto body = FindUnique(Bows, CompileBody);
    if (body == 0) return true;
    const auto tables = CallTarget(body + CompileTablesCallAt);
    if (!Context->CheckExpectedBytes(tables + GetTablesBodyAt, GetTablesBody.data(),
            static_cast<std::uint32_t>(GetTablesBody.size()))) {
        TurnOff(Bows, "the game function that gives the item tables is not the expected one");
        return true;
    }
    GetDataTables = reinterpret_cast<GetDataTablesFn>(Context->exeBase + tables);
    return InstallWrap(Bows, body - CompileBodyAt, &CompileItemsTxt, NextCompileItemsTxt);
}

void InstallHitLoss() noexcept {
    Interactions::DurabilityLossListener listener{};
    listener.structSize = Interactions::DurabilityLossListenerSize;
    listener.callback = OnDurabilityLoss;
    Interactions::ListenerHandle handle{};
    const auto result = Sdk.interactions->registerDurabilityLossListener(Context, &listener, &handle);
    if (result == Interactions::Result::Success) {
        HitLoss.state = "on";
    } else {
        TurnOff(HitLoss, "D2RLoader refused the durability loss listener (result %u)", static_cast<unsigned>(result));
    }
}

auto InstallRules() noexcept -> bool {
    if (NeedsLoss()) {
        InstallHitLoss();
        if (!InstallImpale()) return false;
    }
    if (NeedsEtherealMaximum() && !InstallEtherealMaximum()) return false;
    return !NeedsRanged() || InstallBows();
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
    LARGE_INTEGER ticks{};
    QueryPerformanceCounter(&ticks);
    OwnSeed.store(static_cast<std::uint64_t>(ticks.QuadPart), std::memory_order_relaxed);
    NextSkillDurabilityLoss = nullptr;
    NextCompileItemsTxt = nullptr;
    GetDataTables = nullptr;
    for (auto* rule : {&HitLoss, &ImpaleLoss, &EtherealMaximum, &Bows}) *rule = Rule{rule->name};

    if (!ReadConfiguration()) return false;
    if (Settings.enabled) {
        if (!QueryServices()) {
            context->LogError("Item Durability: this D2RLoader is too old. Update to 1.4.2 or later.");
            return false;
        }
        if (!InstallRules()) {
            context->LogError("Item Durability: a refused change could not be taken out. The plugin does not load.");
            return false;
        }
    }

    D2RL::ConsoleCommandRegistration command{};
    command.name = "item-durability";
    command.description = "Show the item durability settings and counters.";
    command.callback = Status;
    if (!context->RegisterConsoleCommand(command)) {
        context->LogWarn("Item Durability: the status command could not be registered.");
    }

    const char* build = D2RL::GetBuildName(context);
    char message[320]{};  // a rule that could not start has its reason in a line of its own
    std::snprintf(message, sizeof(message),
        "Item Durability 2.0.1 by RuffnecKk is %s: loss resistance on hits %s, for Impale %s, "
        "ethereal maximum change %s, bow and crossbow durability %s (D2R build %s).",
        Settings.enabled ? "active" : "disabled in its settings file",
        HitLoss.state, ImpaleLoss.state, EtherealMaximum.state, Bows.state,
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
