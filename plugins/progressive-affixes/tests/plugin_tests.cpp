// The plugin against fake SDK services: which counts and affixes it writes, what it leaves to the game, and what a
// changed game or a refusing loader does. The bytes are the game's own around each hook, as D2RLoader 1.4.2 loads them.
#include "../src/plugin.cpp"

#include <Windows.h>

#include <functional>
#include <initializer_list>
#include <map>
#include <vector>

namespace {

using namespace RuffnecKk::ProgressiveAffixes;

int Failures = 0;

void Check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    Failures += ok ? 0 : 1;
}

struct Hook {
    Mutations::SiteHookCallback callback{};
    void* userData{};
};

std::string ConfigText, Log, Printed;
std::map<std::uint64_t, Hook> Staged, Sites; // staged, and committed
std::uint64_t StagedWrap{}, Wrapped{};
PickAffixFn Wrapper{};
D2RL::ConsoleCommandCallback Command{};
std::uint64_t RefusedRva{};
int Transactions{}, Cancels{}, Reverts{}, FailedCommit{};
bool OldLoader{}, NextFails{}, RevertFails{};
Mutations::Result RevertError{Mutations::Result::RollbackFailed};
D2RL::MutationService Mutation{};

// The image holds jumps to the fakes. Checks of the game's bytes read GameBytes instead.
constexpr std::uint32_t ImageSize = 0x600000;
std::uint8_t* Image{};
std::map<std::uint32_t, std::uint8_t> GameBytes;

void Put(std::uint32_t rva, std::initializer_list<int> bytes) {
    for (const auto byte : bytes) GameBytes[rva++] = static_cast<std::uint8_t>(byte);
}

void ResetGameBytes() {
    GameBytes.clear();
    Put(0x153B00, {0x44,0x8B,0xCA,0x48,0x8B,0xD1,0x45,0x85,0xC9,0x7F,0x03,0x33,0xC0,0xC3,0x8B,0x01,0x8B,0x49,0x04,0x4C,
        0x69,0xC0,0xC5,0x90,0xC6,0x6A,0x4C,0x03,0xC1,0x41,0x8D,0x49});
    Put(0x300A90, {0x48,0x83,0xEC,0x28,0x0F,0xB6,0xC1,0x48,0x89,0x44,0x24,0x38,0x48,0x83,0xF8,0x04,0x72,0x19,0x48,0x8D,
        0x44,0x24,0x38,0x48});
    Put(0x34A0E0, {0x48,0x83,0xEC,0x28,0x48,0x85,0xC9,0x75,0x1A,0x88,0x4C,0x24,0x30,0x48,0x8D,0x4C,0x24,0x30,0xE8,0x49,
        0xC7,0xFF,0xFF,0x84});
    Put(0x373890, {0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x6C,0x24,0x18,0x48,0x89,0x74,0x24,0x20,0x57,0x41,0x56,0x41,0x57,
        0x48,0x83,0xEC,0x20});
    Put(0x314110, {0x40,0x57,0x48,0x83,0xEC,0x30,0x8B,0xFA,0xE8,0x73,0xC9,0xFE,0xFF,0x3B,0xB8,0xA8});
    Put(0x374130, {0x48,0x89,0x5C,0x24,0x10,0x57,0x48,0x83,0xEC,0x20,0x48,0x8B,0xF9,0x48,0x85,0xC9});
    Put(0x3D4220, {0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x48});
    Put(0x58AE00, {0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57});
    Put(0x442C78, {0x8B,0x82,0xA8,0x00,0x00,0x00,0x45,0x33,0xFF,0x48,0x8B,0xF2,0x48,0x8B,0xF9,0x41,0x8B,0xEF});
    Put(0x442CDC, {0x8B,0x86,0xB4,0x00,0x00,0x00,0x44,0x8B,0xCB,0x48,0x8B,0x0F,0x85,0xC0,0x89,0x44,0x24,0x28,0x8B,0xD3,
        0x0F,0x4F,0xEB,0x44,0x89,0x7C,0x24,0x20});
    Put(0x58A1E7, {0x41,0x8B,0x4C,0x24,0x18,0x4C,0x8B,0xF0,0x83,0xF9,0x1E,0x48,0x89,0x44,0x24,0x40,0xB8,0x03,0x00,0x00,
        0x00,0x41,0x8B,0xDD,0x0F,0x9F,0xC3,0xFF,0xC3,0x83,0xF9,0x32,0x0F,0x4F,0xD8,0xB8,0x04,0x00,0x00,0x00,0x83,0xF9,
        0x46,0x49,0x8B,0xCE,0x0F,0x4F,0xD8,0x8D,0x50,0x01,0xE8,0xE0,0x98,0xBC,0xFF,0x3B,0xD8,0x0F,0x47,0xC3,0x85,0xC0});
    Put(0x58BC62, {0x83,0xF8,0x3A,0x75,0x29,0x8B,0x0B,0x4C,0x8B,0xCB,0x4C,0x69,0xE1,0xC5,0x90,0xC6,0x6A,0x8B,0x4B,0x04,
        0x4C,0x03,0xE1,0x49,0x8B,0xCC,0x44,0x89,0x23,0x48,0xC1,0xE9,0x20,0x41,0x83,0xE4,0x01,0x89,0x4B,0x04,0x41,0x83,
        0xC4,0x03,0xEB,0x1E,0xBA,0x08,0x00,0x00,0x00,0x48,0x8B,0xCB,0xE8,0xC3,0xB4,0xDD,0xFF,0x48,0x63,0xC8,0x4C,0x8D,
        0x25,0xC9,0x31,0x7B,0x01,0x4C,0x8B,0xCB,0x45,0x8B,0x24,0x8C,0x33,0xDB,0x45,0x85,0xE4});
    Put(0x58BD1B, {0x41,0x8B,0x45,0x00});
    Put(0x58BD4B, {0x48,0x8B,0xCF,0xE8,0x8D,0x1E,0xDE,0xFF});
    Put(0x58BD93, {0x48,0x8B,0x44,0x24,0x40});
    Put(0x58BDCC, {0x48,0x8B,0xCF,0xE8,0x6C,0x1D,0xDE,0xFF});
}

auto CheckBytes(const D2RL::PluginContext*, std::uint64_t rva, const void* bytes, std::uint32_t size) noexcept -> bool {
    for (std::uint32_t i = 0; i < size; ++i) {
        const auto found = GameBytes.find(static_cast<std::uint32_t>(rva) + i);
        if (found == GameBytes.end() || found->second != static_cast<const std::uint8_t*>(bytes)[i]) return false;
    }
    return true;
}

// The game: one item, its generation data and the tables that the plugin reads.
alignas(8) std::uint8_t Tables[0x1700]{};
alignas(8) std::uint8_t Unit[0x40]{}, ItemData[0x80]{}, BaseRecord[0x200]{}, Generation[0x100]{};
alignas(8) std::uint8_t PropertyRecords[PropertyRecordStride * 2]{};
std::vector<std::uint8_t> TypeRecords;
std::vector<ItemTypeCode> TypeCodes;
std::int32_t ItemType{};
AffixRecord Affixes[10]{}; // 0-4 suffixes: five life tiers; 5-8 prefixes: three mana tiers, one strength; 9 automagic
int NativePicks{}, NativeApplies{};
std::uint32_t NextNative{}, Applied{};

std::uint32_t __fastcall FakeRoll(void* seed, std::int32_t range) noexcept {
    std::uint32_t parts[2]{};
    std::memcpy(parts, seed, sizeof(parts));
    const auto next = std::uint64_t{parts[0]} * 0x6AC690C5ULL + parts[1];
    std::memcpy(seed, &next, sizeof(next));
    return range <= 0 ? 0 : static_cast<std::uint32_t>(next) % static_cast<std::uint32_t>(range);
}
std::uint8_t* __fastcall FakeTables(std::uint8_t) noexcept { return Tables; }
std::uint8_t __fastcall FakeContext(const void*) noexcept { return 1; }
std::int32_t __fastcall FakeCheckType(const void*, std::int32_t id) noexcept { return id == ItemType; }
const std::uint8_t* __fastcall FakeBase(std::uint8_t, std::int32_t) noexcept { return BaseRecord; }
std::int32_t __fastcall FakeClass(const void*) noexcept { return 8; }
std::int32_t __fastcall FakeFit(const void*, const AffixRecord*) noexcept { return 1; }

// The game's picker: the row it was asked for when there is one, else NextNative.
std::uint32_t __fastcall NativePick(
        std::uint8_t*, std::int32_t, std::int32_t, std::int32_t apply, std::int32_t prefix, std::int32_t wanted) {
    ++NativePicks;
    const auto id = wanted > 0 ? static_cast<std::uint32_t>(wanted) + (prefix ? 5U : 0U) : NextNative;
    if (apply) ++NativeApplies, Applied = id;
    return id;
}

template <typename T>
void Set(std::uint8_t* at, std::size_t offset, T value) {
    std::memcpy(at + offset, &value, sizeof(value));
}

void Jump(std::uint32_t rva, const void* target) {
    const std::uint8_t code[]{0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0}; // mov rax, target; jmp rax
    std::memcpy(Image + rva, code, sizeof(code));
    std::memcpy(Image + rva + 2, &target, sizeof(target));
}

void BuildGame() {
    Image = static_cast<std::uint8_t*>(
        VirtualAlloc(nullptr, ImageSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    Jump(0x153B00, reinterpret_cast<const void*>(&FakeRoll));
    Jump(0x300A90, reinterpret_cast<const void*>(&FakeTables));
    Jump(0x34A0E0, reinterpret_cast<const void*>(&FakeContext));
    Jump(0x373890, reinterpret_cast<const void*>(&FakeCheckType));
    Jump(0x314110, reinterpret_cast<const void*>(&FakeBase));
    Jump(0x374130, reinterpret_cast<const void*>(&FakeClass));
    Jump(0x3D4220, reinterpret_cast<const void*>(&FakeFit));

    // Properties 0 to 1: one stat each
    for (int code = 0; code < 2; ++code) {
        auto* record = PropertyRecords + code * PropertyRecordStride;
        record[PropertyFunctionsOffset] = 1;
        for (std::size_t slot = 0; slot < MaxPropertySlots; ++slot) {
            Set<std::int16_t>(record, PropertyStatsOffset + slot * 2, slot == 0 ? static_cast<std::int16_t>(7 + code) : -1);
        }
    }
    for (int row = 0; row < 10; ++row) {
        auto& affix = Affixes[row];
        const int tier = row < 5 ? row : row - 5;
        affix.properties = {AffixProperty{row == 8 ? 1 : 0, 0, tier * 10 + 1, tier * 10 + 10},
            AffixProperty{-1, 0, 0, 0}, AffixProperty{-1, 0, 0, 0}};
        affix.spawnable = affix.rare = affix.frequency = 1;
        affix.level = 1;
        affix.group = row < 5 ? 26 : 115;
        affix.forClass = 255;
    }
    Set(Tables, AffixRecordsOffset, &Affixes[0]);
    Set<std::uint64_t>(Tables, AffixCountOffset, 10);
    Set(Tables, FirstSuffixOffset, &Affixes[0]);
    Set(Tables, FirstPrefixOffset, &Affixes[5]);
    Set(Tables, FirstAutoAffixOffset, &Affixes[9]);
    Set(Tables, PropertyRecordsOffset, &PropertyRecords[0]);
    Set<std::uint64_t>(Tables, PropertyCountOffset, 2);
    Set(Unit, ItemDataOffset, &ItemData[0]);
    Set<std::uint16_t>(ItemData, ItemDataVersionOffset, 100);
    BaseRecord[BaseItemLevelOffset] = 1;
}

// Every item type that the settings name, in one table.
void BuildTypes(const Config& config) {
    TypeCodes.clear();
    const auto add = [](const auto& categories) {
        for (const auto& category : categories) {
            for (const auto& code : category.itemTypes) if (!code.wildcard) TypeCodes.push_back(code);
        }
    };
    add(config.magic), add(config.rare), add(config.crafted);
    TypeRecords.assign((TypeCodes.size() + 1) * ItemTypeRecordStride, 0);
    for (std::size_t i = 0; i < TypeCodes.size(); ++i) {
        std::memcpy(&TypeRecords[i * ItemTypeRecordStride], TypeCodes[i].bytes.data(), TypeCodes[i].bytes.size());
    }
    Set(Tables, ItemTypesRecordsOffset, TypeRecords.data());
    Set<std::uint64_t>(Tables, ItemTypesCountOffset, TypeCodes.size() + 1);
}

void MakeItem(const char* type, std::int32_t quality, std::int32_t level, std::uint64_t seed = 1) {
    ItemType = static_cast<std::int32_t>(TypeCodes.size()); // a type without a category
    for (std::size_t i = 0; i < TypeCodes.size(); ++i) {
        if (std::string_view(TypeCodes[i].bytes.data(), 4) == type) ItemType = static_cast<std::int32_t>(i);
        if (std::string_view(TypeCodes[i].bytes.data(), 4) == type) break;
    }
    Set(ItemData, 0, quality);
    Set(ItemData, ItemDataSeedOffset, seed * 0x9E3779B97F4A7C15ULL);
    Set(ItemData, ItemDataLevelOffset, level);
    Set(Generation, GenerationItemLevelOffset, level);
}

void AddLog(const D2RL::PluginContext*, const char* line) noexcept { (Log += line) += '\n'; }
auto ReadText(const D2RL::PluginContext*, char* output, std::uint32_t size, std::uint32_t*) noexcept -> bool {
    if (ConfigText.size() + 1 > size) return false;
    std::memcpy(output, ConfigText.c_str(), ConfigText.size() + 1);
    return true;
}
auto AddCommand(const D2RL::PluginContext*, const D2RL::ConsoleCommandRegistration* command) noexcept -> bool {
    Command = command->callback;
    return true;
}
void Print(const D2RL::PluginContext*, const char* line, D2RL::ConsoleMessageKind) noexcept { Printed = line; }
auto Find(const D2RL::PluginContext*, D2RL::ServiceId id, std::uint32_t, const void** service) noexcept
    -> D2RL::ServiceQueryResult {
    if (id != D2RL::MutationService::Id) return D2RL::ServiceQueryResult::Unavailable;
    *service = &Mutation;
    return D2RL::ServiceQueryResult::Success;
}

const D2RL::PluginApi Api{.apiSize = D2RL::PluginApiSize, .logInfo = AddLog, .logWarn = AddLog, .logError = AddLog,
    .readConfig = ReadText, .checkExpectedBytes = CheckBytes, .registerConsoleCommand = AddCommand,
    .writeConsoleMessage = Print, .queryService = Find};
D2RL::PluginContext Fake{.contextSize = D2RL::PluginContextSize, .abiVersion = D2RL_PLUGIN_ABI_VERSION, .api = &Api};

void FakeServices() {
    Mutation.serviceVersion = D2RL::MutationService::AbiVersion;
    Mutation.beginTransaction = [](const D2RL::PluginContext*, Mutations::TransactionHandle* transaction) noexcept {
        *transaction = static_cast<Mutations::TransactionHandle>(++Transactions);
        Staged.clear();
        StagedWrap = 0;
        return Mutations::Result::Success;
    };
    Mutation.stageSiteHook = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                 const Mutations::SiteHookRequest* request, Mutations::OperationHandle* operation) noexcept {
        if (request->rva == RefusedRva) return Mutations::Result::Conflict;
        if (request->structSize != Mutations::SiteHookRequestSize || request->expectedSize < Mutations::MinSiteHookSize
            || !CheckBytes(nullptr, request->rva, request->expectedBytes, request->expectedSize)) {
            return Mutations::Result::InvalidArgument;
        }
        Staged[request->rva] = {request->callback, request->userData};
        *operation = request->rva;
        return Mutations::Result::Success;
    };
    Mutation.stageFunctionWrap = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                     const Mutations::FunctionWrapRequest* request,
                                     Mutations::OperationHandle* operation) noexcept {
        if (request->functionRva == RefusedRva) return Mutations::Result::Conflict;
        StagedWrap = request->functionRva;
        Wrapper = reinterpret_cast<PickAffixFn>(request->wrapper);
        *operation = request->functionRva;
        return Mutations::Result::Success;
    };
    Mutation.commit = [](const D2RL::PluginContext*, Mutations::TransactionHandle transaction,
                          Mutations::CommitResult* result) noexcept {
        if (static_cast<int>(transaction) == FailedCommit) {
            result->failureReason = Mutations::FailureReason::ChangedByPlugin;
            std::memcpy(result->ownerPluginId, "other-plugin", 13);
            return RevertFails ? Mutations::Result::RollbackFailed : Mutations::Result::CommitFailed;
        }
        Sites.insert(Staged.begin(), Staged.end());
        if (StagedWrap != 0) Wrapped = StagedWrap;
        return Mutations::Result::Success;
    };
    Mutation.cancelTransaction = [](const D2RL::PluginContext*, Mutations::TransactionHandle) noexcept {
        ++Cancels;
        return Mutations::Result::Success;
    };
    Mutation.revertTransaction = [](const D2RL::PluginContext*, Mutations::TransactionHandle) noexcept {
        ++Reverts;
        if (RevertFails) return RevertError;
        for (const auto& site : Staged) Sites.erase(site.first);
        Wrapped = 0;
        return Mutations::Result::Success;
    };
    Mutation.getFunctionWrapNext = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                       Mutations::OperationHandle operation, void** next) noexcept {
        *next = NextFails || operation != 0x58AE00 ? nullptr : reinterpret_cast<void*>(&NativePick);
        return Mutations::Result::Success;
    };
}

auto Start(const std::string& text) -> bool {
    ConfigText = text;
    Log.clear();
    Sites.clear();
    Wrapped = 0;
    Transactions = Cancels = Reverts = 0;
    Mutation.serviceSize = OldLoader ? 72 : sizeof(Mutation);
    Fake.exeBase = reinterpret_cast<std::uintptr_t>(Image);
    return D2RLoaderLoadPlugin(&Fake);
}

auto Replaced(std::string text, const std::string& from, const std::string& to) -> std::string {
    const auto at = text.find(from);
    if (at == std::string::npos) {
        std::printf("FAIL: the default settings have no \"%s\"\n", from.c_str());
        ++Failures;
        return text;
    }
    return text.replace(at, from.size(), to);
}

auto Address(const void* at) -> std::uint64_t { return reinterpret_cast<std::uintptr_t>(at); }

auto Run(std::uint64_t rva, Mutations::SiteContext site) -> Mutations::SiteContext {
    const auto& hook = Sites.at(rva);
    hook.callback(&site, hook.userData);
    return site;
}

auto RareSite() -> Mutations::SiteContext {
    Mutations::SiteContext site{};
    site.rbx = Address(ItemData + ItemDataSeedOffset);
    site.rdi = Address(Unit);
    site.r13 = Address(Generation);
    site.r12 = 77;
    return site;
}

auto CraftedSite() -> Mutations::SiteContext {
    Mutations::SiteContext site{};
    site.rcx = Address(ItemData + ItemDataSeedOffset);
    site.r15 = Address(Unit);
    site.r12 = Address(Generation);
    site.rax = 77;
    return site;
}

// The affix that the game stores for a Rare item after it picked one.
auto Stored(std::uint32_t picked, bool prefix, std::int32_t wanted = -1) -> std::uint32_t {
    std::uint8_t stack[0x50]{};
    const void* slot = &wanted;
    Mutations::SiteContext site{};
    site.rdi = Address(Unit);
    site.rdx = picked;
    if (prefix) {
        Set(stack, 0x40, slot);
        site.rsp = Address(stack);
    } else {
        site.r13 = Address(slot);
    }
    const auto after = Run(prefix ? 0x58BDCC : 0x58BD4B, site);
    Check(after.resumeRva == 0 && after.rdi == site.rdi && after.r13 == site.r13,
        "the game goes on to store the affix itself");
    return static_cast<std::uint32_t>(after.rdx);
}

const std::vector<std::uint64_t> CountSites{0x442C78, 0x442CDC, 0x58A21B, 0x58BC67, 0x58BC90};

auto HookedSites() -> std::vector<std::uint64_t> {
    std::vector<std::uint64_t> rvas;
    for (const auto& site : Sites) rvas.push_back(site.first);
    return rvas;
}

} // namespace

int main() {
    FakeServices();
    BuildGame();
    ResetGameBytes();
    const std::string defaults = DefaultConfigToml;

    Check(Start(Replaced(defaults, "enabled = true", "enabled = false")) && Sites.empty() && Transactions == 0,
        "the master switch changes nothing in the game");
    Check(Start(defaults) && HookedSites() == CountSites && Wrapped == 0,
        "the default settings hook the affix counts only");
    BuildTypes(Settings);

    // Magic
    void* wrapper = Unit;
    Mutations::SiteContext magic{};
    magic.rcx = magic.rdi = Address(&wrapper);
    magic.rdx = magic.rsi = Address(Generation);
    magic.rax = 77;
    MakeItem("weap", 4, 65);
    auto after = Run(0x442C78, magic);
    Check(after.rax == 1 && after.resumeRva == 0x442C7E && after.rcx == magic.rcx && after.rdx == magic.rdx,
        "a Magic weapon at ilvl 65 must take a prefix");
    after = Run(0x442CDC, magic);
    Check(after.rax == 1 && after.resumeRva == 0x442CE2, "and a suffix");
    MakeItem("weap", 4, 64);
    Check(Run(0x442C78, magic).resumeRva == 0 && Run(0x442CDC, magic).resumeRva == 0
            && Run(0x442C78, magic).rax == 77,
        "below ilvl 65 the game reads its own values");
    MakeItem("none", 4, 99);
    Check(Run(0x442C78, magic).resumeRva == 0, "a Magic item of another type stays the game's");
    auto empty = magic;
    empty.rcx = empty.rdx = 0;
    Check(Run(0x442C78, empty).resumeRva == 0, "missing item data stays the game's");

    // Rare
    for (const auto rva : {0x58BC67, 0x58BC90}) {
        MakeItem("none", 6, 85);
        after = Run(static_cast<std::uint64_t>(rva), RareSite());
        Check(after.r12 == 6 && after.resumeRva == 0x58BCAE && after.r9 == after.rbx,
            "a Rare item at ilvl 85 gets six affixes and the game keeps its seed");
        MakeItem("jewl", 6, 85);
        Check(Run(static_cast<std::uint64_t>(rva), RareSite()).r12 == 4, "a Rare jewel at ilvl 85 gets four");
    }
    int counts[8]{};
    for (std::uint64_t seed = 1; seed <= 8000; ++seed) {
        MakeItem("none", 6, 1, seed);
        ++counts[Run(0x58BC90, RareSite()).r12 & 7];
    }
    Check(counts[3] + counts[4] + counts[5] + counts[6] == 8000 && std::abs(counts[3] - 1000) < 150
            && std::abs(counts[4] - 3000) < 200 && std::abs(counts[6] - 1000) < 150,
        "at ilvl 1 the counts follow the configured chances");
    auto noSeed = RareSite();
    noSeed.rbx = 0;
    after = Run(0x58BC90, noSeed);
    Check(after.resumeRva == 0 && after.r12 == 77, "without a seed the game rolls the count");
    MakeItem("none", 6, 0);
    Check(Run(0x58BC90, RareSite()).resumeRva == 0, "without an item level the game rolls the count");

    // Crafted
    MakeItem("none", 8, 71);
    after = Run(0x58A21B, CraftedSite());
    Check(after.rax == 4 && after.resumeRva == 0x58A225, "a Crafted item at ilvl 71 gets four affixes");
    MakeItem("none", 8, 31);
    after = Run(0x58A21B, CraftedSite());
    Check(after.rax >= 2 && after.rax <= 4, "a Crafted item at ilvl 31 gets two to four");
    auto noLevel = CraftedSite();
    noLevel.r12 = 0;
    after = Run(0x58A21B, noLevel);
    Check(after.resumeRva == 0 && after.rax == 77, "without generation data the game rolls the count");

    D2RL::ConsoleCommandContext command{};
    command.plugin = &Fake;
    Command(nullptr, &command, nullptr);
    Check(Printed.find("Progressive Affixes 0.4.0: active") == 0
            && Printed.find("tier reroll=off") != std::string::npos,
        "the status command reports the counts and that the reroll is off");

    // Tiers, at 100% for every quality
    auto always = Replaced(defaults, "[affix_tiers]", "[affix_tiers]\nfrom_level_90 = [100, 100, 100]");
    const auto tierBlock = always.find("[affix_tiers]");
    always.replace(always.find("enabled = false", tierBlock), 15, "enabled = true ");
    const std::vector<std::uint64_t> allSites{
        0x442C78, 0x442CDC, 0x58A21B, 0x58BC67, 0x58BC90, 0x58BD4B, 0x58BDCC};
    Check(Start(always) && HookedSites() == allSites && Wrapped == 0x58AE00, "the reroll adds one wrap and two hooks");

    int upgraded = 0;
    bool inFamily = true;
    int best = 0;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
        MakeItem("none", 6, 90, seed);
        std::int32_t none = -1;
        Mutations::SiteContext site{};
        site.rdi = Address(Unit), site.rdx = 1, site.r13 = Address(&none);
        const auto id = Run(0x58BD4B, site).rdx;
        inFamily = inFamily && id >= 1 && id <= 5;
        upgraded += id > 1;
        best += id == 5;
    }
    Check(inFamily && upgraded > 140 && upgraded < 180 && best > 20 && best < 60,
        "a Rare suffix of the lowest of five tiers rises in about four of five rolls, within its family");
    MakeItem("none", 6, 90);
    Check(Stored(5, false) == 5, "the top suffix tier stays");
    Check(Stored(1, false, 1) == 1, "a suffix that the drop asked for stays");
    Check(Stored(9, true) == 9, "a prefix without other tiers stays");
    Check(Stored(6, true, 1) == 6, "a prefix that the drop asked for stays");
    bool prefixes = false, prefixFamily = true;
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        MakeItem("none", 6, 90, seed);
        const auto id = Stored(6, true);
        prefixes = prefixes || id > 6;
        prefixFamily = prefixFamily && id >= 6 && id <= 8;
    }
    Check(prefixes && prefixFamily, "a Rare prefix rises within its own three tiers");
    MakeItem("none", 7, 90);
    Check(Stored(1, false) == 1, "a unique item is left alone");

    // Magic and Crafted items take their affix in the picker.
    for (const auto quality : {4, 8}) {
        bool raised = false, applied = true;
        for (std::uint64_t seed = 1; seed <= 20; ++seed) {
            MakeItem("none", quality, 90, seed);
            NextNative = 6, NativePicks = NativeApplies = 0, Applied = 0;
            const auto id = Wrapper(Unit, 1, 1, 1, 1, 0);
            raised = raised || id > 6;
            applied = applied && id >= 6 && id <= 8 && Applied == id && NativePicks == 2 && NativeApplies == 1;
        }
        Check(raised && applied, "the picker applies the raised affix once, and only that one");
    }
    NextNative = 0, NativePicks = 0;
    Check(Wrapper(Unit, 1, 0, 1, 0, 0) == 0 && NativePicks == 1, "no affix stays no affix");
    MakeItem("none", 7, 90);
    NextNative = 1, NativePicks = 0;
    Check(Wrapper(Unit, 1, 1, 1, 0, 0) == 1 && NativePicks == 1, "other qualities go straight to the game");

    // One changed byte in the game: the counts stop the plugin, the reroll turns off alone.
    for (const auto rva : {0x153B05, 0x300A95, 0x34A0E5, 0x373895, 0x442C79, 0x442C7E, 0x442CDD, 0x442CE2, 0x58A21C,
             0x58A225, 0x58BC67, 0x58BC90, 0x58BCAE}) {
        GameBytes[static_cast<std::uint32_t>(rva)] ^= 0x40;
        Check(!Start(always) && Sites.empty() && Log.find("is not the expected one") != std::string::npos,
            "changed affix-count code: nothing is hooked and the plugin does not load");
        ResetGameBytes();
    }
    for (const auto rva : {0x58AE05, 0x314115, 0x374135, 0x3D4225, 0x58BD1C, 0x58BD4C, 0x58BD94, 0x58BDCD}) {
        GameBytes[static_cast<std::uint32_t>(rva)] ^= 0x40;
        Check(Start(always) && HookedSites() == CountSites && Wrapped == 0
                && Log.find("reroll could not be installed and is off") != std::string::npos,
            "changed reroll code: the counts stay and the reroll is off");
        ResetGameBytes();
    }

    // A loader that refuses
    for (const auto rva : CountSites) {
        RefusedRva = rva;
        Check(!Start(always) && Sites.empty() && Cancels == 1, "a refused count hook leaves none of them");
    }
    for (const std::uint64_t rva : {0x58AE00, 0x58BD4B, 0x58BDCC}) {
        RefusedRva = rva;
        Check(Start(always) && HookedSites() == CountSites && Wrapped == 0 && Cancels == 1,
            "a refused reroll hook leaves the counts only");
    }
    RefusedRva = 0;
    FailedCommit = 1;
    Check(!Start(always) && Sites.empty() && Log.find("changed by other-plugin") != std::string::npos,
        "a conflict in the counts names the other plugin");
    FailedCommit = 2;
    Check(Start(always) && HookedSites() == CountSites && Wrapped == 0, "a conflict in the reroll keeps the counts");
    RevertFails = true;
    Check(!Start(always), "a reroll hook that cannot be taken out stops the load");
    FailedCommit = 0, RevertFails = false, NextFails = true;
    Check(Start(always) && HookedSites() == CountSites && Wrapped == 0 && Reverts == 1,
        "a wrap without a continuation is taken out");
    RevertFails = true;
    Check(!Start(always), "and stops the load when it cannot be");
    RevertError = Mutations::Result::Unavailable;
    Check(!Start(always), "whatever the reason that D2RLoader gives");
    NextFails = RevertFails = false;
    OldLoader = true;
    Check(!Start(defaults) && Log.find("Update to 1.4.2") != std::string::npos, "an older loader is refused");
    OldLoader = false;
    Check(!Start("[plugin]\nenabled = maybe\n") && Sites.empty(), "a bad settings file loads nothing");

    // After unloading, a late call must reach the game unchanged.
    Check(Start(always), "the plugin loads again");
    MakeItem("none", 6, 90);
    D2RLoaderUnloadPlugin();
    Check(Run(0x58BC90, RareSite()).resumeRva == 0 && Run(0x442C78, magic).resumeRva == 0 && Stored(1, false) == 1,
        "unloaded, every choice is the game's");
    NativePicks = 0;
    Check(Wrapper(Unit, 1, 1, 1, 0, 0) == 0 && NativePicks == 0, "and the picker keeps no old address");

    std::printf("%d failure(s)\n", Failures);
    return Failures == 0 ? 0 : 1;
}
