#include <D2RLPlugin/api.h>

#include "default_config.hpp"
#include "policy.hpp"
#include "tier_reroll.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace RuffnecKk::ProgressiveAffixes {
namespace {

namespace Mutations = D2RL::Mutations;

constexpr std::size_t MaximumConfigBytes = 65'536;
constexpr std::uint32_t MaximumLoggedSelections = 256;

// Addresses of D2R 3.2.92777, whose game code D2RLoader 1.4.2 loads for every later build.
constexpr std::uintptr_t GeneralSeedRollRva = 0x153B00;
constexpr std::uintptr_t GetDataTablesRva = 0x300A90;
constexpr std::uintptr_t GetItemContextRva = 0x34A0E0;
constexpr std::uintptr_t CheckItemTypeRva = 0x373890;

// Affix counts: where each generator reads or rolls its count, and where it goes on with it
constexpr std::uintptr_t MagicPrefixRva = 0x442C78;
constexpr std::uintptr_t MagicPrefixResumeRva = 0x442C7E;
constexpr std::uintptr_t MagicSuffixRva = 0x442CDC;
constexpr std::uintptr_t MagicSuffixResumeRva = 0x442CE2;
constexpr std::uintptr_t CraftedCountCodeRva = 0x58A1E7;
constexpr std::uintptr_t CraftedCountRva = 0x58A21B;
constexpr std::uintptr_t CraftedCountResumeRva = 0x58A225;
constexpr std::uintptr_t RareCountCodeRva = 0x58BC62;
constexpr std::uintptr_t RareJewelCountRva = 0x58BC67;
constexpr std::uintptr_t RareCountRva = 0x58BC90;
constexpr std::uintptr_t RareCountResumeRva = 0x58BCAE;

// Affix tier reroll. PickAffix picks one affix and can apply it. The Rare generator calls the picker behind it
// directly, through an address of D2RLoader's own, so its picks are changed where it stores them.
constexpr std::uintptr_t PickAffixRva = 0x58AE00;
constexpr std::uintptr_t RareWantedSuffixRva = 0x58BD1B;
constexpr std::uintptr_t RareStoreSuffixRva = 0x58BD4B;
constexpr std::uintptr_t RareWantedPrefixRva = 0x58BD93;
constexpr std::uintptr_t RareStorePrefixRva = 0x58BDCC;
constexpr std::size_t RareWantedPrefixStackOffset = 0x40;
constexpr std::uintptr_t GetBaseItemRva = 0x314110;
constexpr std::uintptr_t GetItemClassRva = 0x374130;
constexpr std::uintptr_t AffixTypesFitRva = 0x3D4220;

constexpr std::size_t AffixRecordsOffset = 0x15E8;
constexpr std::size_t AffixCountOffset = 0x15F0;
constexpr std::size_t FirstSuffixOffset = 0x1600;
constexpr std::size_t FirstPrefixOffset = 0x1608;
constexpr std::size_t FirstAutoAffixOffset = 0x1610;
constexpr std::size_t PropertyRecordsOffset = 0x240;
constexpr std::size_t PropertyCountOffset = 0x248;
constexpr std::size_t PropertyRecordStride = 0x30;
constexpr std::size_t PropertyFunctionsOffset = 0x18;
constexpr std::size_t PropertyStatsOffset = 0x20;
constexpr std::size_t ItemClassIdOffset = 0x04;
constexpr std::size_t ItemDataOffset = 0x10;
constexpr std::size_t ItemDataSeedOffset = 0x04;
constexpr std::size_t ItemDataLevelOffset = 0x38;
constexpr std::size_t ItemDataVersionOffset = 0x40;
constexpr std::size_t BaseItemLevelOffset = 0x10D;
constexpr std::size_t BaseItemMagicLevelOffset = 0x150;
constexpr std::int32_t MagicQuality = 4;
constexpr std::int32_t RareQuality = 6;
constexpr std::int32_t CraftedQuality = 8;
constexpr std::size_t MaxTierCandidates = 128;

constexpr std::uintptr_t ItemTypesRecordsOffset = 0x1348;
constexpr std::uintptr_t ItemTypesCountOffset = 0x1350;
constexpr std::size_t GenerationItemLevelOffset = 0x18;

using SeedRollFn = std::uint32_t(__fastcall*)(void*, std::int32_t) noexcept;
using GetDataTablesFn = std::uint8_t*(__fastcall*)(std::uint8_t) noexcept;
using GetItemContextFn = std::uint8_t(__fastcall*)(const void*) noexcept;
using CheckItemTypeFn = std::int32_t(__fastcall*)(const void*, std::int32_t) noexcept;
// item, spawnable only, must take one, apply, prefix, wanted (1-based within the prefix or suffix table)
using PickAffixFn = std::uint32_t(__fastcall*)(
    std::uint8_t*, std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t);
using GetBaseItemFn = const std::uint8_t*(__fastcall*)(std::uint8_t, std::int32_t) noexcept;
using GetItemClassFn = std::int32_t(__fastcall*)(const void*) noexcept;
using AffixTypesFitFn = std::int32_t(__fastcall*)(const void*, const AffixRecord*) noexcept;

struct ResolvedCategory {
    std::array<std::int32_t, MaxTypesPerCategory> ids{};
    std::size_t idCount{};
    bool wildcard{};
};

struct ResolvedTypeCache {
    const void* dataTables{};
    const void* records{};
    std::uint64_t recordCount{};
    bool initialized{};
    bool valid{};
    std::array<ResolvedCategory, MaxCategories> magic{};
    std::array<ResolvedCategory, MaxCategories> rare{};
    std::array<ResolvedCategory, MaxCategories> crafted{};
};

const D2RL::PluginContext* Context{};
std::uint8_t* Base{};
Config Settings{};
std::string LoadedConfigPath{"ruffneckk-progressive-affixes.toml"};
SeedRollFn GeneralSeedRoll{};
GetDataTablesFn GetDataTables{};
GetItemContextFn GetItemContext{};
CheckItemTypeFn CheckItemType{};
const D2RL::MutationService* Mutator{};
std::atomic<bool> Operational{};
std::atomic<bool> RuntimeConfigRejected{};
std::atomic<std::uint32_t> ResolvedTypeCount{};
std::atomic<std::uint32_t> UnresolvedTypeCount{};
std::atomic<std::uint64_t> MagicSelections{};
std::atomic<std::uint64_t> RareSelections{};
std::atomic<std::uint64_t> CraftedSelections{};
std::atomic_flag RuntimeConfigErrorLogged = ATOMIC_FLAG_INIT;
std::atomic_bool TypeResolutionReported{};
std::atomic<std::uint32_t> MagicSelectionsLogged{};
std::atomic<std::uint32_t> RareSelectionsLogged{};
std::atomic<std::uint32_t> CraftedSelectionsLogged{};
thread_local ResolvedTypeCache TypeCache{};
std::atomic<PickAffixFn> NextPickAffix{};
GetBaseItemFn GetBaseItem{};
GetItemClassFn GetItemClass{};
AffixTypesFitFn AffixTypesFit{};
std::atomic<bool> TierRerollActive{};
std::atomic<bool> TierRerollRefused{};
std::atomic<bool> TierApplyMismatchLogged{};

// Magic, Rare and Crafted, in this order.
struct TierCounters {
    std::atomic<std::uint64_t> picks{};
    std::atomic<std::uint64_t> upgrades{};
    std::atomic<std::uint32_t> logged{};
};
std::array<TierCounters, 3> Tiers{};
constexpr std::array<const char*, 3> TierQualityNames{"Magic", "Rare", "Crafted"};

template <typename Function>
Function At(std::uintptr_t rva) noexcept {
    return reinterpret_cast<Function>(Base + rva);
}

bool LoadConfig() noexcept {
    Settings = {};
    LoadedConfigPath = "ruffneckk-progressive-affixes.toml";

    // Not d2rlplugin_embed_config: D2RLoader 1.4.2 appends every declared default that a file lacks, which puts
    // simple-format tables into an advanced file.
    static_cast<void>(Context->EnsureConfig(DefaultConfigToml));

    std::array<char, MaximumConfigBytes> buffer{};
    std::uint32_t requiredSize{};
    if (!Context->ReadConfig(
            buffer.data(),
            static_cast<std::uint32_t>(buffer.size()),
            &requiredSize)) {
        Context->LogError(requiredSize > buffer.size()
            ? "ProgressiveAffixes: configuration exceeds 65535 bytes."
            : "ProgressiveAffixes: configuration could not be read.");
        return false;
    }

    try {
        std::istringstream input{std::string(buffer.data())};
        Settings = ParseConfig(input);
    } catch (const std::exception& exception) {
        const auto message = std::string(
            "ProgressiveAffixes: invalid TOML (")
            + exception.what()
            + "); nothing was changed in the game.";
        Context->LogError(message.c_str());
        return false;
    }
    if (!Settings.ignoredSimpleTables.empty()) {
        std::string message =
            "ProgressiveAffixes: the configuration mixes the simple and advanced formats; "
            "the advanced settings are used and these tables are ignored:";
        for (const auto& table : Settings.ignoredSimpleTables) message += " [" + table + "]";
        message += '.';
        Context->LogWarn(message.c_str());
    }
    if (Settings.ignoredDiagnosticsTable) {
        Context->LogWarn(
            "ProgressiveAffixes: the configuration sets diagnostics twice; "
            "[plugin] diagnostics is used and [diagnostics] enabled is ignored.");
    }
    return true;
}

void LogSelection(
        std::atomic<std::uint32_t>& logged,
        const char* quality,
        const std::string& category,
        std::int32_t itemLevel,
        std::int32_t affixCount) noexcept {
    if (!Settings.diagnostics || !Context) return;
    const auto number = logged.fetch_add(1, std::memory_order_relaxed) + 1;
    if (number > MaximumLoggedSelections) return;
    char message[256]{};
    std::snprintf(
        message,
        sizeof(message),
        "ProgressiveAffixes diagnostics: %s selection %u used category=%s, ilvl=%d, affixes=%d.",
        quality,
        number,
        category.c_str(),
        itemLevel,
        affixCount);
    Context->LogInfo(message);
}

template <typename Category>
bool ResolveCategories(
        const std::vector<Category>& configured,
        std::array<ResolvedCategory, MaxCategories>& resolved,
        const void* records,
        std::uint64_t recordCount,
        std::uint32_t& resolvedCount,
        std::uint32_t& unresolvedCount) noexcept {
    for (std::size_t categoryIndex = 0; categoryIndex < configured.size(); ++categoryIndex) {
        const auto& source = configured[categoryIndex];
        auto& target = resolved[categoryIndex];
        target = {};
        target.wildcard = source.itemTypes.size() == 1 && source.itemTypes.front().wildcard;
        if (target.wildcard) continue;
        for (const auto& code : source.itemTypes) {
            const auto id = FindItemTypeId(records, recordCount, code);
            if (id < 0) {
                ++unresolvedCount;
                continue;
            }
            target.ids[target.idCount++] = id;
            ++resolvedCount;
        }
        if (target.idCount != source.itemTypes.size()) return false;
    }
    return true;
}

bool RefreshTypeCache(const void* item) noexcept {
    if (!item || !GetItemContext || !GetDataTables) return false;
    const auto itemContext = GetItemContext(item);
    auto* dataTables = GetDataTables(itemContext);
    if (!dataTables) return false;
    const auto* records = *reinterpret_cast<const std::uint8_t* const*>(
        dataTables + ItemTypesRecordsOffset);
    const auto recordCount = *reinterpret_cast<const std::uint64_t*>(
        dataTables + ItemTypesCountOffset);
    if (!records || recordCount == 0 || recordCount > 4096) return false;
    if (TypeCache.initialized
            && TypeCache.dataTables == dataTables
            && TypeCache.records == records
            && TypeCache.recordCount == recordCount) {
        return TypeCache.valid;
    }

    TypeCache = {};
    TypeCache.initialized = true;
    TypeCache.dataTables = dataTables;
    TypeCache.records = records;
    TypeCache.recordCount = recordCount;
    std::uint32_t resolvedCount{};
    std::uint32_t unresolvedCount{};
    const auto valid =
        ResolveCategories(
            Settings.magic,
            TypeCache.magic,
            records,
            recordCount,
            resolvedCount,
            unresolvedCount)
        && ResolveCategories(
            Settings.rare,
            TypeCache.rare,
            records,
            recordCount,
            resolvedCount,
            unresolvedCount)
        && ResolveCategories(
            Settings.crafted,
            TypeCache.crafted,
            records,
            recordCount,
            resolvedCount,
            unresolvedCount);
    TypeCache.valid = valid;
    ResolvedTypeCount.store(resolvedCount, std::memory_order_relaxed);
    UnresolvedTypeCount.store(unresolvedCount, std::memory_order_relaxed);
    if (valid && Settings.diagnostics && Context
            && !TypeResolutionReported.exchange(
                true, std::memory_order_acq_rel)) {
        char message[256]{};
        std::snprintf(
            message,
            sizeof(message),
            "ProgressiveAffixes diagnostics: itemtypes cache ready; records=%llu, resolved=%u, unresolved=%u.",
            static_cast<unsigned long long>(recordCount),
            resolvedCount,
            unresolvedCount);
        Context->LogInfo(message);
    }
    if (!valid) {
        RuntimeConfigRejected.store(true, std::memory_order_release);
        if (!RuntimeConfigErrorLogged.test_and_set(std::memory_order_relaxed)) {
            Context->LogError(
                "ProgressiveAffixes: one or more configured item type codes "
                "do not exist in the active itemtypes table; progressive selection refused.");
        }
    }
    return valid;
}

template <typename Category>
const Category* FindCategory(
        const std::vector<Category>& categories,
        const std::array<ResolvedCategory, MaxCategories>& resolved,
        const void* item) noexcept {
    if (!item || !RefreshTypeCache(item)) return nullptr;
    for (std::size_t categoryIndex = 0; categoryIndex < categories.size(); ++categoryIndex) {
        const auto& runtime = resolved[categoryIndex];
        if (runtime.wildcard) return &categories[categoryIndex];
        for (std::size_t typeIndex = 0; typeIndex < runtime.idCount; ++typeIndex) {
            if (CheckItemType(item, runtime.ids[typeIndex]) != 0) {
                return &categories[categoryIndex];
            }
        }
    }
    return nullptr;
}

std::int32_t ItemLevel(const void* generation) noexcept {
    if (!generation) return 0;
    std::int32_t level{};
    std::memcpy(
        &level,
        static_cast<const std::uint8_t*>(generation) + GenerationItemLevelOffset,
        sizeof(level));
    return level >= 1 && level <= 255 ? level : 0;
}

std::uint32_t CustomRoll(void* seed, const WeightedStep& step) noexcept {
    const auto total = TotalWeight(step);
    return seed && GeneralSeedRoll && total != 0
        ? GeneralSeedRoll(seed, static_cast<std::int32_t>(total))
        : 0;
}

// D2RLoader gives each callback below the registers at one place in an affix generator. Setting resumeRva skips
// the game's own choice. Leaving it at 0 runs the game's code, so an item without a matching rule stays vanilla.

// Whether the settings ask for one prefix and one suffix on this Magic item.
const MagicCategory* TwoAffixCategory(std::uint64_t wrapper, const void* generation) noexcept {
    if (!Operational.load(std::memory_order_acquire) || wrapper == 0 || !generation) return nullptr;
    const auto* item = *reinterpret_cast<const void* const*>(static_cast<std::uintptr_t>(wrapper));
    const auto* category = FindCategory(Settings.magic, TypeCache.magic, item);
    const auto* step = category ? FindStep(category->steps, ItemLevel(generation)) : nullptr;
    return step && step->minimumAffixes == 2 ? category : nullptr;
}

const void* Pointer(std::uint64_t value) noexcept {
    return reinterpret_cast<const void*>(static_cast<std::uintptr_t>(value));
}

// The game loads the prefix that the drop asks for. Row 1 makes it take one, whichever that turns out to be.
void __cdecl OnMagicPrefix(Mutations::SiteContext* site, void*) noexcept {
    const auto* generation = Pointer(site->rdx);
    const auto* category = TwoAffixCategory(site->rcx, generation);
    if (!category) return;
    MagicSelections.fetch_add(1, std::memory_order_relaxed);
    LogSelection(MagicSelectionsLogged, "Magic", category->name, ItemLevel(generation), 2);
    site->rax = 1;
    site->resumeRva = MagicPrefixResumeRva;
}

void __cdecl OnMagicSuffix(Mutations::SiteContext* site, void*) noexcept {
    if (!TwoAffixCategory(site->rdi, Pointer(site->rsi))) return;
    site->rax = 1;
    site->resumeRva = MagicSuffixResumeRva;
}

// 0 when the game should choose the count itself.
std::int32_t SelectCount(
        const std::vector<WeightedCategory>& categories,
        const std::array<ResolvedCategory, MaxCategories>& resolved,
        const char* quality,
        std::atomic<std::uint64_t>& selections,
        std::atomic<std::uint32_t>& logged,
        std::uint64_t seed,
        std::uint64_t item,
        std::uint64_t generation) noexcept {
    const auto level = ItemLevel(Pointer(generation));
    if (!Operational.load(std::memory_order_acquire) || seed == 0 || level == 0) return 0;
    const auto* category = FindCategory(categories, resolved, Pointer(item));
    const auto* step = category ? FindStep(category->steps, level) : nullptr;
    if (!step) return 0;
    const auto roll = CustomRoll(reinterpret_cast<void*>(static_cast<std::uintptr_t>(seed)), *step);
    const auto count = PickWeightedCount(*category, *step, roll);
    selections.fetch_add(1, std::memory_order_relaxed);
    LogSelection(logged, quality, category->name, level, count);
    return count;
}

// Both of the game's Rare rolls, for jewels and for other items, start with this callback.
void __cdecl OnRareCount(Mutations::SiteContext* site, void*) noexcept {
    const auto count = SelectCount(
        Settings.rare, TypeCache.rare, "Rare", RareSelections, RareSelectionsLogged,
        site->rbx, site->rdi, site->r13);
    if (count <= 0) return;
    site->r12 = static_cast<std::uint32_t>(count);
    site->r9 = site->rbx; // the skipped code leaves the seed here for the next roll
    site->resumeRva = RareCountResumeRva;
}

void __cdecl OnCraftedCount(Mutations::SiteContext* site, void*) noexcept {
    const auto count = SelectCount(
        Settings.crafted, TypeCache.crafted, "Crafted", CraftedSelections, CraftedSelectionsLogged,
        site->rcx, site->r15, site->r12);
    if (count <= 0) return;
    site->rax = static_cast<std::uint32_t>(count);
    site->resumeRva = CraftedCountResumeRva; // past the roll and the game's own minimum
}

template <typename T>
T ReadAt(const void* from, std::size_t offset) noexcept {
    T value{};
    std::memcpy(&value, static_cast<const std::uint8_t*>(from) + offset, sizeof(value));
    return value;
}

// The index into Tiers and the configured weighting, or -1 for other qualities.
std::int32_t TierQuality(const std::uint8_t* item, std::uint32_t& weighting) noexcept {
    weighting = 0;
    if (!item || !TierRerollActive.load(std::memory_order_acquire)) return -1;
    const auto* data = ReadAt<const std::uint8_t*>(item, ItemDataOffset);
    if (!data) return -1;
    std::int32_t quality{};
    switch (ReadAt<std::int32_t>(data, 0)) {
    case MagicQuality: quality = 0; break;
    case RareQuality: quality = 1; break;
    case CraftedQuality: quality = 2; break;
    default: return -1;
    }
    weighting = AffixTierWeight(
        Settings.affixTiers,
        static_cast<std::size_t>(quality),
        ReadAt<std::int32_t>(data, ItemDataLevelOffset));
    return quality;
}

struct AffixTable {
    const AffixRecord* first{}; // of all three files; affix ids count from 1 here
    const AffixRecord* begin{}; // of the prefix or suffix file
    const AffixRecord* end{};
};

bool ReadAffixTable(const std::uint8_t* tables, bool prefix, AffixTable& table) noexcept {
    const auto* first = ReadAt<const AffixRecord*>(tables, AffixRecordsOffset);
    const auto count = ReadAt<std::uint64_t>(tables, AffixCountOffset);
    const auto* suffixes = ReadAt<const AffixRecord*>(tables, FirstSuffixOffset);
    const auto* prefixes = ReadAt<const AffixRecord*>(tables, FirstPrefixOffset);
    const auto* automatic = ReadAt<const AffixRecord*>(tables, FirstAutoAffixOffset);
    if (!first || count == 0 || count > 65'536) return false;
    table = {first, prefix ? prefixes : suffixes, prefix ? automatic : prefixes};
    return table.begin >= first && table.begin < table.end && table.end <= first + count;
}

// Rolls again within the family of the picked affix and returns the affix to use.
std::uint32_t RerollAffixTier(
        std::uint8_t* item,
        std::uint32_t picked,
        bool prefix,
        std::int32_t quality,
        std::uint32_t weighting) noexcept {
    const auto kind = GetItemContext(item);
    const auto* tables = GetDataTables(kind);
    AffixTable table;
    if (!tables || picked == 0 || !ReadAffixTable(tables, prefix, table)) return picked;
    const auto* current = table.first + (picked - 1);
    if (current < table.begin || current >= table.end) return picked;

    auto* data = ReadAt<std::uint8_t*>(item, ItemDataOffset);
    const auto* base = GetBaseItem(kind, ReadAt<std::int32_t>(item, ItemClassIdOffset));
    const auto* properties = ReadAt<const std::uint8_t*>(tables, PropertyRecordsOffset);
    const auto propertyCount = ReadAt<std::uint64_t>(tables, PropertyCountOffset);
    if (!data || !base || !properties || propertyCount == 0 || propertyCount > 4096) return picked;

    PropertyInfo info;
    const auto lookup = [&](std::int32_t code) noexcept -> const PropertyInfo* {
        if (code < 0 || static_cast<std::uint64_t>(code) >= propertyCount) return nullptr;
        const auto* record = properties + static_cast<std::size_t>(code) * PropertyRecordStride;
        for (std::size_t slot = 0; slot < MaxPropertySlots; ++slot) {
            info.functions[slot] = record[PropertyFunctionsOffset + slot];
            info.stats[slot] = ReadAt<std::int16_t>(record, PropertyStatsOffset + slot * 2);
        }
        return &info;
    };
    Family family;
    if (!MakeFamily(*current, lookup, family)) return picked;

    const auto magicLevel = static_cast<std::int32_t>(base[BaseItemMagicLevelOffset]);
    const auto itemQuality = ReadAt<std::int32_t>(data, 0);
    const AffixRoll roll{
        .affixLevel = AffixLevel(
            ReadAt<std::int32_t>(data, ItemDataLevelOffset),
            base[BaseItemLevelOffset],
            magicLevel),
        .magicLevel = magicLevel,
        .itemClass = GetItemClass(item),
        .itemVersion = ReadAt<std::uint16_t>(data, ItemDataVersionOffset),
        .needsRare = itemQuality == RareQuality || itemQuality == CraftedQuality,
    };
    std::array<TierCandidate, MaxTierCandidates> candidates{};
    std::size_t count{};
    for (const auto* affix = table.begin; affix != table.end; ++affix) {
        Family other;
        if (affix->group != current->group
                || !CanRoll(*affix, roll)
                || !MakeFamily(*affix, lookup, other)
                || other != family
                || AffixTypesFit(item, affix) == 0) {
            continue;
        }
        if (count == candidates.size()) return picked;
        candidates[count++] = {
            static_cast<std::uint32_t>(affix - table.first) + 1,
            AffixWeight(*affix, roll),
            MakeRank(*affix, lookup),
        };
    }

    auto* seed = data + ItemDataSeedOffset;
    const auto result = RerollTier(
        std::span<const TierCandidate>(candidates.data(), count),
        picked,
        weighting,
        [seed](std::uint32_t range) noexcept {
            return GeneralSeedRoll(seed, static_cast<std::int32_t>(range));
        },
        Settings.dynamicRerollPercentage);

    auto& counters = Tiers[static_cast<std::size_t>(quality)];
    counters.picks.fetch_add(1, std::memory_order_relaxed);
    if (result != picked) counters.upgrades.fetch_add(1, std::memory_order_relaxed);
    if (Settings.diagnostics && Context) {
        const auto number = counters.logged.fetch_add(1, std::memory_order_relaxed) + 1;
        if (number <= MaximumLoggedSelections) {
            char message[256]{};
            std::snprintf(
                message,
                sizeof(message),
                "ProgressiveAffixes diagnostics: %s tier roll %u, %s group=%d, rows=%zu, ilvl=%d, id %u -> %u.",
                TierQualityNames[static_cast<std::size_t>(quality)],
                number,
                prefix ? "prefix" : "suffix",
                current->group,
                count,
                ReadAt<std::int32_t>(data, ItemDataLevelOffset),
                picked,
                result);
            Context->LogInfo(message);
        }
    }
    return result;
}

// The rows before the prefix or suffix file.
bool FirstAffixIndex(const std::uint8_t* item, bool prefix, std::uint32_t& index) noexcept {
    const auto* tables = GetDataTables(GetItemContext(item));
    AffixTable table;
    if (!tables || !ReadAffixTable(tables, prefix, table)) return false;
    index = static_cast<std::uint32_t>(table.begin - table.first);
    return true;
}

std::uint32_t __fastcall PickAffixWithTiers(
        std::uint8_t* item,
        std::int32_t spawnable,
        std::int32_t mustTake,
        std::int32_t apply,
        std::int32_t prefix,
        std::int32_t wanted) {
    // Null only between D2RLoader's commit and the next line of InstallTierReroll. No affix is a valid answer.
    const auto next = NextPickAffix.load(std::memory_order_acquire);
    if (!next) return 0;
    std::uint32_t weighting{};
    const auto quality = TierQuality(item, weighting);
    std::uint32_t first{};
    if (quality < 0 || weighting == 0 || !FirstAffixIndex(item, prefix != 0, first)) {
        return next(item, spawnable, mustTake, apply, prefix, wanted);
    }
    // Pick without applying first, because an applied affix cannot be swapped.
    const auto picked = next(item, spawnable, mustTake, 0, prefix, wanted);
    if (picked == 0) return 0;
    // A requested row that D2R could take stays as it is.
    const auto result = IsRequestedRow(picked, first, wanted)
        ? picked
        : RerollAffixTier(item, picked, prefix != 0, quality, weighting);
    if (apply == 0) return result;
    const auto applied = next(
        item, spawnable, 1, apply, prefix, static_cast<std::int32_t>(result - first));
    if (applied != result && Context && !TierApplyMismatchLogged.exchange(true)) {
        Context->LogWarn(
            "ProgressiveAffixes: D2R applied a different affix than the tier reroll asked for.");
    }
    return applied;
}

// The Rare generator picked an affix (edx) and is about to store it on the item (rdi). userData is set for a prefix.
void __cdecl OnRareAffixPicked(Mutations::SiteContext* site, void* userData) noexcept {
    const bool prefix = userData != nullptr;
    auto* item = reinterpret_cast<std::uint8_t*>(static_cast<std::uintptr_t>(site->rdi));
    const auto picked = static_cast<std::uint32_t>(site->rdx);
    std::uint32_t weighting{};
    const auto quality = TierQuality(item, weighting);
    std::uint32_t first{};
    if (picked == 0 || quality < 0 || weighting == 0 || !FirstAffixIndex(item, prefix, first)) return;
    // The affix that the drop asked for in this slot, if any
    const auto* wanted = prefix
        ? ReadAt<const void*>(Pointer(site->rsp), RareWantedPrefixStackOffset)
        : Pointer(site->r13);
    if (!wanted || IsRequestedRow(picked, first, ReadAt<std::int32_t>(wanted, 0))) return;
    site->rdx = RerollAffixTier(item, picked, prefix, quality, weighting);
}

// Changes to the game's code that go in together or not at all. D2RLoader takes them out when the plugin unloads.
class Transaction {
public:
    Transaction() noexcept {
        result_ = Mutator->beginTransaction(Context, &handle_);
        open_ = result_ == Mutations::Result::Success;
    }
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    ~Transaction() {
        if (open_) static_cast<void>(Mutator->cancelTransaction(Context, handle_));
    }

    void Site(
            std::uint64_t rva,
            std::span<const std::uint8_t> expected,
            Mutations::SiteHookCallback callback,
            void* userData = nullptr) noexcept {
        if (result_ != Mutations::Result::Success) return;
        Mutations::SiteHookRequest request{};
        request.structSize = Mutations::SiteHookRequestSize;
        request.rva = rva;
        request.expectedBytes = expected.data();
        request.expectedSize = static_cast<std::uint32_t>(expected.size());
        request.callback = callback;
        request.userData = userData;
        Mutations::OperationHandle operation{};
        result_ = Mutator->stageSiteHook(Context, handle_, &request, &operation);
    }

    void Wrap(std::uint64_t rva, void* wrapper) noexcept {
        if (result_ != Mutations::Result::Success) return;
        Mutations::FunctionWrapRequest request{};
        request.structSize = Mutations::FunctionWrapRequestSize;
        request.functionRva = rva;
        request.wrapper = wrapper;
        result_ = Mutator->stageFunctionWrap(Context, handle_, &request, &wrap_);
    }

    bool Commit(const char* what) noexcept {
        Mutations::CommitResult commit{};
        commit.structSize = Mutations::CommitResultSize;
        if (result_ == Mutations::Result::Success) {
            result_ = Mutator->commit(Context, handle_, &commit);
            if (result_ == Mutations::Result::Success) {
                open_ = false;
                return true;
            }
        }
        char message[320]{};
        std::snprintf(
            message,
            sizeof(message),
            "ProgressiveAffixes: D2RLoader refused the %s hooks (result %u, reason %u%s%.63s).",
            what,
            static_cast<unsigned>(result_),
            static_cast<unsigned>(commit.failureReason),
            commit.ownerPluginId[0] != '\0' ? ", changed by " : "",
            commit.ownerPluginId);
        Context->LogError(message);
        return false;
    }

    // The function that the wrapper continues with. Takes the changes out again when there is none.
    void* Next() noexcept {
        void* next{};
        if (Mutator->getFunctionWrapNext(Context, handle_, wrap_, &next) == Mutations::Result::Success && next) {
            return next;
        }
        result_ = Mutator->revertTransaction(Context, handle_);
        stuck_ = result_ != Mutations::Result::Success;
        return nullptr;
    }

    // Whether a refused change may still be in the game.
    bool Stuck() const noexcept { return stuck_ || result_ == Mutations::Result::RollbackFailed; }

private:
    Mutations::TransactionHandle handle_{Mutations::InvalidTransactionHandle};
    Mutations::OperationHandle wrap_{Mutations::InvalidOperationHandle};
    Mutations::Result result_{};
    bool open_{};
    bool stuck_{};
};

struct Fingerprint {
    const char* name;
    std::uintptr_t rva;
    std::span<const std::uint8_t> bytes;
    bool function{}; // a function that the plugin calls: other plugins may hook it if they call the original
};

bool Validate(std::span<const Fingerprint> fingerprints) noexcept {
    for (const auto& expected : fingerprints) {
        const auto size = static_cast<std::uint32_t>(expected.bytes.size());
        if (expected.function
                ? D2RL::CheckExpectedBytesOrCallThrough(Context, expected.rva, expected.bytes.data(), size)
                : Context->CheckExpectedBytes(expected.rva, expected.bytes.data(), size)) {
            continue;
        }
        char message[192]{};
        std::snprintf(
            message,
            sizeof(message),
            "ProgressiveAffixes: the game code for the %s (0x%llX) is not the expected one.",
            expected.name,
            static_cast<unsigned long long>(expected.rva));
        Context->LogError(message);
        return false;
    }
    return true;
}

// The code around each hook, so that every resume address is known to start an instruction.
constexpr std::array<std::uint8_t, 18> MagicPrefixCode{
    0x8B,0x82,0xA8,0x00,0x00,0x00,0x45,0x33,0xFF,
    0x48,0x8B,0xF2,0x48,0x8B,0xF9,0x41,0x8B,0xEF,
};
constexpr std::array<std::uint8_t, 27> MagicSuffixCode{
    0x8B,0x86,0xB4,0x00,0x00,0x00,0x44,0x8B,0xCB,
    0x48,0x8B,0x0F,0x85,0xC0,0x89,0x44,0x24,0x28,
    0x8B,0xD3,0x0F,0x4F,0xEB,0x44,0x89,0x7C,0x24,
};
// From the item level read to the test of the count
constexpr std::array<std::uint8_t, 64> CraftedCountCode{
    0x41,0x8B,0x4C,0x24,0x18,0x4C,0x8B,0xF0,
    0x83,0xF9,0x1E,0x48,0x89,0x44,0x24,0x40,
    0xB8,0x03,0x00,0x00,0x00,0x41,0x8B,0xDD,
    0x0F,0x9F,0xC3,0xFF,0xC3,0x83,0xF9,0x32,
    0x0F,0x4F,0xD8,0xB8,0x04,0x00,0x00,0x00,
    0x83,0xF9,0x46,0x49,0x8B,0xCE,0x0F,0x4F,
    0xD8,0x8D,0x50,0x01,0xE8,0xE0,0x98,0xBC,
    0xFF,0x3B,0xD8,0x0F,0x47,0xC3,0x85,0xC0,
};
// From the jewel test, over both rolls, to the test of the count
constexpr std::array<std::uint8_t, 81> RareCountCode{
    0x83,0xF8,0x3A,0x75,0x29,0x8B,0x0B,0x4C,0x8B,
    0xCB,0x4C,0x69,0xE1,0xC5,0x90,0xC6,0x6A,0x8B,
    0x4B,0x04,0x4C,0x03,0xE1,0x49,0x8B,0xCC,0x44,
    0x89,0x23,0x48,0xC1,0xE9,0x20,0x41,0x83,0xE4,
    0x01,0x89,0x4B,0x04,0x41,0x83,0xC4,0x03,0xEB,
    0x1E,0xBA,0x08,0x00,0x00,0x00,0x48,0x8B,0xCB,
    0xE8,0xC3,0xB4,0xDD,0xFF,0x48,0x63,0xC8,0x4C,
    0x8D,0x25,0xC9,0x31,0x7B,0x01,0x4C,0x8B,0xCB,
    0x45,0x8B,0x24,0x8C,0x33,0xDB,0x45,0x85,0xE4,
};

bool InstallCounts(bool& stuck) noexcept {
    constexpr std::array<std::uint8_t, 32> generalRoll{
        0x44,0x8B,0xCA,0x48,0x8B,0xD1,0x45,0x85,
        0xC9,0x7F,0x03,0x33,0xC0,0xC3,0x8B,0x01,
        0x8B,0x49,0x04,0x4C,0x69,0xC0,0xC5,0x90,
        0xC6,0x6A,0x4C,0x03,0xC1,0x41,0x8D,0x49,
    };
    constexpr std::array<std::uint8_t, 24> getDataTables{
        0x48,0x83,0xEC,0x28,0x0F,0xB6,0xC1,0x48,
        0x89,0x44,0x24,0x38,0x48,0x83,0xF8,0x04,
        0x72,0x19,0x48,0x8D,0x44,0x24,0x38,0x48,
    };
    constexpr std::array<std::uint8_t, 24> getItemContext{
        0x48,0x83,0xEC,0x28,0x48,0x85,0xC9,0x75,
        0x1A,0x88,0x4C,0x24,0x30,0x48,0x8D,0x4C,
        0x24,0x30,0xE8,0x49,0xC7,0xFF,0xFF,0x84,
    };
    constexpr std::array<std::uint8_t, 24> checkItemType{
        0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x6C,
        0x24,0x18,0x48,0x89,0x74,0x24,0x20,0x57,
        0x41,0x56,0x41,0x57,0x48,0x83,0xEC,0x20,
    };
    const Fingerprint fingerprints[]{
        {"seed roll", GeneralSeedRollRva, generalRoll, true},
        {"game tables", GetDataTablesRva, getDataTables, true},
        {"item table bank", GetItemContextRva, getItemContext, true},
        {"item type test", CheckItemTypeRva, checkItemType, true},
        {"Magic prefix", MagicPrefixRva, MagicPrefixCode},
        {"Magic suffix", MagicSuffixRva, MagicSuffixCode},
        {"Crafted affix count", CraftedCountCodeRva, CraftedCountCode},
        {"Rare affix count", RareCountCodeRva, RareCountCode},
    };
    if (!Validate(fingerprints)) return false;
    GeneralSeedRoll = At<SeedRollFn>(GeneralSeedRollRva);
    GetDataTables = At<GetDataTablesFn>(GetDataTablesRva);
    GetItemContext = At<GetItemContextFn>(GetItemContextRva);
    CheckItemType = At<CheckItemTypeFn>(CheckItemTypeRva);

    const std::span crafted{CraftedCountCode};
    const std::span rare{RareCountCode};
    Transaction transaction;
    transaction.Site(MagicPrefixRva, std::span{MagicPrefixCode}.first(6), OnMagicPrefix);
    transaction.Site(MagicSuffixRva, std::span{MagicSuffixCode}.first(6), OnMagicSuffix);
    transaction.Site(CraftedCountRva, crafted.subspan(CraftedCountRva - CraftedCountCodeRva, 5), OnCraftedCount);
    transaction.Site(RareJewelCountRva, rare.subspan(RareJewelCountRva - RareCountCodeRva, 5), OnRareCount);
    transaction.Site(RareCountRva, rare.subspan(RareCountRva - RareCountCodeRva, 5), OnRareCount);
    const auto installed = transaction.Commit("affix-count");
    stuck = transaction.Stuck();
    return installed;
}

// Separate from the affix counts: a refusal here turns off only the reroll.
bool InstallTierReroll(bool& stuck) noexcept {
    constexpr std::array<std::uint8_t, 16> pickAffix{
        0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,
        0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,
    };
    constexpr std::array<std::uint8_t, 16> getBaseItem{
        0x40,0x57,0x48,0x83,0xEC,0x30,0x8B,0xFA,
        0xE8,0x73,0xC9,0xFE,0xFF,0x3B,0xB8,0xA8,
    };
    constexpr std::array<std::uint8_t, 16> getItemClass{
        0x48,0x89,0x5C,0x24,0x10,0x57,0x48,0x83,
        0xEC,0x20,0x48,0x8B,0xF9,0x48,0x85,0xC9,
    };
    constexpr std::array<std::uint8_t, 16> affixTypesFit{
        0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,
        0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x48,
    };
    // mov eax, [r13]: the suffix that the drop asked for
    constexpr std::array<std::uint8_t, 4> rareWantedSuffix{0x41,0x8B,0x45,0x00};
    // mov rax, [rsp+0x40]: where the drop keeps the prefix that it asked for
    constexpr std::array<std::uint8_t, 5> rareWantedPrefix{0x48,0x8B,0x44,0x24,0x40};
    // mov rcx, rdi; call the function that stores edx. D2RLoader changed the bytes just before, so the hook is here.
    constexpr std::array<std::uint8_t, 8> rareStoreSuffix{0x48,0x8B,0xCF,0xE8,0x8D,0x1E,0xDE,0xFF};
    constexpr std::array<std::uint8_t, 8> rareStorePrefix{0x48,0x8B,0xCF,0xE8,0x6C,0x1D,0xDE,0xFF};
    const Fingerprint fingerprints[]{
        {"affix picker", PickAffixRva, pickAffix, true},
        {"base item record", GetBaseItemRva, getBaseItem, true},
        {"item class", GetItemClassRva, getItemClass, true},
        {"affix item types", AffixTypesFitRva, affixTypesFit, true},
        {"requested Rare suffix", RareWantedSuffixRva, rareWantedSuffix},
        {"requested Rare prefix", RareWantedPrefixRva, rareWantedPrefix},
        {"stored Rare suffix", RareStoreSuffixRva, rareStoreSuffix},
        {"stored Rare prefix", RareStorePrefixRva, rareStorePrefix},
    };
    if (!Validate(fingerprints)) return false;
    GetBaseItem = At<GetBaseItemFn>(GetBaseItemRva);
    GetItemClass = At<GetItemClassFn>(GetItemClassRva);
    AffixTypesFit = At<AffixTypesFitFn>(AffixTypesFitRva);

    Transaction transaction;
    transaction.Wrap(PickAffixRva, reinterpret_cast<void*>(&PickAffixWithTiers));
    transaction.Site(RareStoreSuffixRva, rareStoreSuffix, OnRareAffixPicked);
    transaction.Site(RareStorePrefixRva, rareStorePrefix, OnRareAffixPicked, &TierRerollActive);
    auto* next = transaction.Commit("affix tier") ? transaction.Next() : nullptr;
    stuck = transaction.Stuck();
    if (!next) return false;
    NextPickAffix.store(reinterpret_cast<PickAffixFn>(next), std::memory_order_release);
    return true;
}


auto Status(
        D2R::Game::Client*,
        const D2RL::ConsoleCommandContext* command,
        void*) noexcept -> D2RL::ConsoleCommandResult {
    if (!command || !command->plugin) return D2RL::ConsoleCommandResult::Failed;
    char message[1024]{};
    std::snprintf(
        message,
        sizeof(message),
        "Progressive Affixes 0.4.0: %s; diagnostics=%s; config=%s; categories magic=%zu rare=%zu crafted=%zu; types resolved=%u unresolved=%u; selections magic=%llu rare=%llu crafted=%llu; tier reroll=%s levels=%zu dynamic=%s; tiers raised magic=%llu/%llu rare=%llu/%llu crafted=%llu/%llu.",
        RuntimeConfigRejected.load(std::memory_order_acquire)
            ? "runtime configuration rejected"
            : (Operational.load(std::memory_order_acquire) ? "active" : "disabled"),
        Settings.diagnostics ? "true" : "false",
        LoadedConfigPath.c_str(),
        Settings.magic.size(),
        Settings.rare.size(),
        Settings.crafted.size(),
        ResolvedTypeCount.load(std::memory_order_relaxed),
        UnresolvedTypeCount.load(std::memory_order_relaxed),
        static_cast<unsigned long long>(MagicSelections.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(RareSelections.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(CraftedSelections.load(std::memory_order_relaxed)),
        TierRerollRefused.load(std::memory_order_acquire)
            ? "refused"
            : (TierRerollActive.load(std::memory_order_acquire) ? "active" : "off"),
        Settings.affixTiers.size(),
        Settings.dynamicRerollPercentage ? "true" : "false",
        static_cast<unsigned long long>(Tiers[0].upgrades.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(Tiers[0].picks.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(Tiers[1].upgrades.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(Tiers[1].picks.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(Tiers[2].upgrades.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(Tiers[2].picks.load(std::memory_order_relaxed)));
    command->plugin->WriteConsoleMessage(message);
    return D2RL::ConsoleCommandResult::Handled;
}

} // namespace
} // namespace RuffnecKk::ProgressiveAffixes

namespace {

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-progressive-affixes",
    .name = "Progressive Affixes",
    .version = "0.4.0",
    .author = "RuffnecKk",
    .description = "Increases generated item affix counts as item levels rise, and can favor higher affix tiers.",
    .flags = D2RL::PluginFlags::Server | D2RL::PluginFlags::NativeHooks,
};

} // namespace

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
    return &Info;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(
        const D2RL::PluginContext* context) noexcept -> bool {
    using namespace RuffnecKk::ProgressiveAffixes;
    if (!D2RL::HasContext(context)
        || context->abiVersion != D2RL_PLUGIN_ABI_VERSION) {
        return false;
    }
    Context = context;
    Base = reinterpret_cast<std::uint8_t*>(context->exeBase);
    Operational.store(false, std::memory_order_release);
    RuntimeConfigRejected.store(false, std::memory_order_release);
    ResolvedTypeCount.store(0, std::memory_order_relaxed);
    UnresolvedTypeCount.store(0, std::memory_order_relaxed);
    MagicSelections.store(0, std::memory_order_relaxed);
    RareSelections.store(0, std::memory_order_relaxed);
    CraftedSelections.store(0, std::memory_order_relaxed);
    RuntimeConfigErrorLogged.clear(std::memory_order_relaxed);
    TypeResolutionReported.store(false, std::memory_order_relaxed);
    MagicSelectionsLogged.store(0, std::memory_order_relaxed);
    RareSelectionsLogged.store(0, std::memory_order_relaxed);
    CraftedSelectionsLogged.store(0, std::memory_order_relaxed);
    TierRerollActive.store(false, std::memory_order_release);
    TierRerollRefused.store(false, std::memory_order_release);
    TierApplyMismatchLogged.store(false, std::memory_order_release);
    for (auto& counters : Tiers) {
        counters.picks.store(0, std::memory_order_relaxed);
        counters.upgrades.store(0, std::memory_order_relaxed);
        counters.logged.store(0, std::memory_order_relaxed);
    }
    TypeCache = {};
    if (!Base) {
        Context->LogError(
            "ProgressiveAffixes: D2R executable base is unavailable.");
        return false;
    }
    if (!LoadConfig()) return false;
    if (!Settings.enabled) {
        const auto message = std::string(
            "Progressive Affixes 0.4.0 by RuffnecKk loaded disabled; config=")
            + LoadedConfigPath + ".";
        Context->LogInfo(message.c_str());
        static_cast<void>(Context->RegisterConsoleCommand(
            "progressive-affixes",
            Status,
            "Show progressive affix configuration and counters."));
        return true;
    }
    const auto* runtimeBuild = D2RL::GetBuildName(context);
    char buildMessage[192]{};
    std::snprintf(buildMessage, sizeof(buildMessage),
        "ProgressiveAffixes: observed D2R build-name=%s; validating the complete native fingerprint.",
        runtimeBuild && runtimeBuild[0] != '\0' ? runtimeBuild : "unknown");
    Context->LogInfo(buildMessage);
    if (Context->QueryService(&Mutator) != D2RL::ServiceQueryResult::Success
            || !D2RL::HasMutationServiceField(Mutator, D2RL::MutationServiceRevertTransactionFieldEnd)) {
        Context->LogError("ProgressiveAffixes: this D2RLoader is too old. Update to 1.4.2 or later.");
        return false;
    }
    bool stuck{};
    if (!InstallCounts(stuck)) {
        Context->LogError("ProgressiveAffixes: the affix counts could not be hooked; the plugin does not load.");
        return false;
    }
    Operational.store(true, std::memory_order_release);
    // Turned off, or with every weighting at 0, nothing more is hooked.
    if (Settings.affixTiersEnabled && AnyAffixTiers(Settings.affixTiers)) {
        if (InstallTierReroll(stuck)) {
            TierRerollActive.store(true, std::memory_order_release);
            Context->LogInfo(Settings.dynamicRerollPercentage
                ? "ProgressiveAffixes: affix tier reroll active; chance leans with the first tier."
                : "ProgressiveAffixes: affix tier reroll active; chance is the configured percentage.");
            for (const auto& step : Settings.affixTiers) {
                char weightings[160]{};
                std::snprintf(
                    weightings,
                    sizeof(weightings),
                    "ProgressiveAffixes: affix tiers from ilvl %d: magic=%.2f, rare=%.2f, crafted=%.2f.",
                    step.minimumItemLevel,
                    step.weights[0] / 100.0,
                    step.weights[1] / 100.0,
                    step.weights[2] / 100.0);
                Context->LogInfo(weightings);
            }
        } else if (stuck) {
            Operational.store(false, std::memory_order_release);
            Context->LogError(
                "ProgressiveAffixes: a refused affix tier hook could not be taken out; the plugin does not load.");
            return false;
        } else {
            TierRerollRefused.store(true, std::memory_order_release);
            Context->LogError(
                "ProgressiveAffixes: the affix tier reroll could not be installed and is off; "
                "the affix-count settings stay active.");
        }
    }
    if (!Context->RegisterConsoleCommand(
            "progressive-affixes",
            Status,
            "Show progressive affix configuration and counters.")) {
        Context->LogWarn(
            "ProgressiveAffixes: optional status command could not be registered.");
    }
    const auto message = std::string(
        "Progressive Affixes 0.4.0 by RuffnecKk active; config=")
        + LoadedConfigPath + ".";
    Context->LogInfo(message.c_str());
    return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
    using namespace RuffnecKk::ProgressiveAffixes;
    Operational.store(false, std::memory_order_release);
    TierRerollActive.store(false, std::memory_order_release);
    if (Context && Settings.diagnostics) {
        char message[320]{};
        std::snprintf(
            message,
            sizeof(message),
            "ProgressiveAffixes diagnostics: stopped; resolved=%u, unresolved=%u, selections magic=%llu rare=%llu crafted=%llu.",
            ResolvedTypeCount.load(std::memory_order_relaxed),
            UnresolvedTypeCount.load(std::memory_order_relaxed),
            static_cast<unsigned long long>(
                MagicSelections.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(
                RareSelections.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(
                CraftedSelections.load(std::memory_order_relaxed)));
        Context->LogInfo(message);
    }
    NextPickAffix.store(nullptr, std::memory_order_release);
    CheckItemType = nullptr;
    GetItemContext = nullptr;
    GetDataTables = nullptr;
    GeneralSeedRoll = nullptr;
    Mutator = nullptr;
    Base = nullptr;
    Context = nullptr;
}
