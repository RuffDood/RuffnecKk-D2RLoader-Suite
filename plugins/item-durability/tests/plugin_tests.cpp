// The plugin against fake SDK services: which losses stop, what Impale does, what the ethereal hook writes, and what a
// bad loader or settings file does. The game is a small image with the real code around each hook.
#include "../src/plugin.cpp"

#include <vector>

namespace {

using namespace RuffnecKk::ItemDurability;
namespace Units = D2RL::Units;

int Failures = 0;

void Check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    Failures += ok ? 0 : 1;
}

constexpr D2RL::UnitHandle Owner = 1, NormalSpear = 2, EtherealSpear = 3, Javelins = 4;
alignas(16) char NativeUnits[8]{};

auto Native(D2RL::UnitHandle unit) noexcept -> D2RL::Native::Unit* {
    return reinterpret_cast<D2RL::Native::Unit*>(&NativeUnits[unit]);
}

std::string ConfigText, Log, Printed;
std::size_t LongestLine = 0;
std::uint32_t Roll = 0, Rolls = 0, NativeSkillLosses = 0, Cancels = 0, Reverts = 0;
D2RL::UnitHandle RolledUnit = 0;
bool RollFails = false, ItemReadFails = false, HandleFails = false, OldLoader = false, CommitFails = false,
     NextFails = false, ListenerRefused = false;
bool RevertFails = false;
std::uint64_t RefusedRva = 0;
Interactions::DurabilityLossCallback Loss = nullptr;
Mutations::SiteHookCallback Ethereal = nullptr;
SkillDurabilityLossFn Impale = nullptr;
CompileItemsTxtFn Compile = nullptr;
D2RL::ConsoleCommandCallback Command = nullptr;
std::vector<std::uint64_t> Hooked;

D2RL::ItemInteractionService Interaction{};
D2RL::ItemService Item{};
D2RL::MutationService Mutation{};
D2RL::UnitService Unit{};

void __fastcall NativeSkillLoss(NativeGame*, NativeUnit*, NativeUnit*, std::int32_t chance, std::int32_t amount) noexcept {
    if (chance == 50 && amount == 1) ++NativeSkillLosses;
}

auto Find(const D2RL::PluginContext*, D2RL::ServiceId id, std::uint32_t, const void** service) noexcept
    -> D2RL::ServiceQueryResult {
    *service = id == D2RL::ItemInteractionService::Id ? static_cast<const void*>(&Interaction)
        : id == D2RL::ItemService::Id                 ? static_cast<const void*>(&Item)
        : id == D2RL::MutationService::Id             ? static_cast<const void*>(&Mutation)
                                                      : static_cast<const void*>(&Unit);
    return D2RL::ServiceQueryResult::Success;
}

void AddLog(const D2RL::PluginContext*, const char* line) noexcept {
    Log += line;
    Log += '\n';
}

auto ReadText(const D2RL::PluginContext*, char* output, std::uint32_t size, std::uint32_t*) noexcept -> bool {
    if (ConfigText.size() + 1 > size) return false;
    ConfigText.copy(output, ConfigText.size());
    output[ConfigText.size()] = '\0';
    return true;
}

constexpr std::uint32_t ImageSize = 0x600000;
std::uint8_t* Image = nullptr;

void Put(std::uint32_t rva, std::initializer_list<int> bytes) {
    for (const auto byte : bytes) Image[rva++] = static_cast<std::uint8_t>(byte);
}

// The item tables: bank 1 only. Item 0 is a sword, item 1 a bow, both without durability.
alignas(8) std::uint8_t Tables[0x1600]{};
std::uint8_t ItemRecords[CompiledItemRecordStride * 2]{}, TypeRecords[CompiledItemTypeRecordStride * 2]{};
std::uint32_t NativeCompiles = 0;
auto __fastcall FakeTables(std::uint8_t bank) noexcept -> std::uint8_t* { return bank == 1 ? Tables : nullptr; }

void __fastcall NativeCompile(std::uint8_t bank) noexcept {
    ++NativeCompiles;
    std::memset(ItemRecords, 0, sizeof(ItemRecords));
    std::memset(TypeRecords, 0, sizeof(TypeRecords));
    ItemRecords[CompiledItemNoDurabilityOffset] = 1;
    ItemRecords[CompiledItemRecordStride + CompiledItemNoDurabilityOffset] = 1;
    ItemRecords[CompiledItemRecordStride + CompiledItemPrimaryTypeOffset] = 1;
    const auto sword = PackItemTypeCode('s', 'w', 'o'), bow = PackItemTypeCode('b', 'o', 'w');
    std::memcpy(TypeRecords, &sword, 4);
    std::memcpy(TypeRecords + CompiledItemTypeRecordStride, &bow, 4);
    auto* items = ItemRecords;
    auto* types = TypeRecords;
    const std::uint64_t count = bank == 1 ? 2 : 0;
    std::memcpy(Tables + 0x15A0, &items, 8);
    std::memcpy(Tables + 0x15A8, &count, 8);
    std::memcpy(Tables + 0x1348, &types, 8);
    std::memcpy(Tables + 0x1350, &count, 8);
}

// D2R 3.2.92777 as D2RLoader 1.4.2 leaves it, at the game's own RVAs. Function entries hold the jump of another
// plugin's hook, which must not matter.
void BuildImage() {
    if (Image == nullptr) {
        Image = static_cast<std::uint8_t*>(
            VirtualAlloc(nullptr, ImageSize, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    }
    std::memset(Image, 0, ImageSize);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(Image);
    dos->e_lfanew = 0x80;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(Image + 0x80);
    nt->FileHeader.NumberOfSections = 1;
    nt->FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
    auto* section = IMAGE_FIRST_SECTION(nt);
    section->VirtualAddress = 0x1000;
    section->Misc.VirtualSize = ImageSize - 0x1000;
    section->Characteristics = IMAGE_SCN_MEM_EXECUTE;
    for (const auto entry : {0x5590C0, 0x315FD0}) Put(entry, {0xE9, 0x11, 0x22, 0x33, 0x00});
    Put(0x5590D4, {0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xE9, 0xBA, 0x2D, 0x00, 0x00, 0x00, 0x49, 0x8B, 0xC8, 0x41, 0x8B, 0xF1,
        0x49, 0x8B, 0xD8, 0xE8, 0xA3, 0xA7, 0xE1, 0xFF, 0x85, 0xC0, 0x0F, 0x84, 0x3F, 0x01, 0x00, 0x00});
    Put(0x55880B, {0x44, 0x8B, 0xCB, 0x89, 0x44, 0x24, 0x20, 0x4D, 0x8B, 0xC5, 0x48, 0x8B, 0xD7, 0x48, 0x8B, 0xCE, 0xE8,
        0xA0, 0x08, 0x00, 0x00});
    Put(0x443510, {0x45, 0x33, 0xC0, 0x48, 0x8B, 0xCF, 0x41, 0x8D, 0x50, 0x49, 0xE8, 0xA1, 0x13, 0xEB, 0xFF, 0x99, 0x45,
        0x33, 0xC9, 0x2B, 0xC2, 0x48, 0x8B, 0xCF, 0xD1, 0xF8, 0x41, 0x8D, 0x51, 0x49, 0x44, 0x8D, 0x40, 0x01, 0xE8, 0x09,
        0x44, 0xEB, 0xFF});
    Put(0x315FF0, {0xB8, 0x40, 0x1A, 0x00, 0x00, 0xE8, 0xE6, 0xB0, 0xFB, 0x00, 0x48, 0x2B, 0xE0, 0x48, 0x8B, 0x05, 0xC4,
        0x52, 0x6B, 0x02, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0x30, 0x19, 0x00, 0x00, 0x0F, 0xB6, 0xF1, 0x88, 0x4C, 0x24,
        0x40, 0xE8, 0x76, 0xAA, 0xFE, 0xFF, 0x4C, 0x8B, 0xE8});
    // The tables function: its entry jumps to FakeTables, the rest is the game's.
    Put(0x300A90, {0xE9, 0x6B, 0x05, 0x00, 0x00, 0x90, 0x90, 0x48, 0x89, 0x44, 0x24, 0x38, 0x48, 0x83, 0xF8, 0x04, 0x72,
        0x19});
    Put(0x301000, {0x48, 0xB8});  // mov rax, FakeTables; jmp rax
    const auto target = reinterpret_cast<std::uintptr_t>(&FakeTables);
    std::memcpy(Image + 0x301002, &target, sizeof(target));
    Put(0x30100A, {0xFF, 0xE0});
}

auto CheckBytes(const D2RL::PluginContext*, std::uint64_t rva, const void* bytes, std::uint32_t size) noexcept -> bool {
    return rva + size <= ImageSize && std::memcmp(Image + rva, bytes, size) == 0;
}

auto AddCommand(const D2RL::PluginContext*, const D2RL::ConsoleCommandRegistration* command) noexcept -> bool {
    Command = command->callback;
    return true;
}
void Print(const D2RL::PluginContext*, const char* line, D2RL::ConsoleMessageKind) noexcept {
    Printed += line;
    Printed += '\n';
    LongestLine = (std::max)(LongestLine, std::strlen(line));
}

const D2RL::PluginApi Api{.apiSize = D2RL::PluginApiSize, .logInfo = AddLog, .logWarn = AddLog, .logError = AddLog,
    .readConfig = ReadText, .checkExpectedBytes = CheckBytes,
    .registerConsoleCommand = AddCommand, .writeConsoleMessage = Print, .queryService = Find};
D2RL::PluginContext Fake{.contextSize = D2RL::PluginContextSize, .api = &Api, .exeBase = 0};

template<class Service>
void Full(Service& service) {
    service.serviceSize = sizeof(Service);
    service.serviceVersion = Service::AbiVersion;
}

void FakeServices() {
    Full(Interaction), Full(Item), Full(Mutation), Full(Unit);
    Interaction.registerDurabilityLossListener = [](const D2RL::PluginContext*,
                                                     const Interactions::DurabilityLossListener* listener,
                                                     Interactions::ListenerHandle* handle) noexcept {
        if (ListenerRefused) return Interactions::Result::Unavailable;
        Loss = listener->callback;
        *handle = 1;
        return Interactions::Result::Success;
    };
    Item.getItemInfoForUnit = [](const D2RL::PluginContext*, D2RL::UnitHandle unit, Items::ItemInfo* info) noexcept {
        if (ItemReadFails) return Items::Result::NotFound;
        info->stateFlags = unit == EtherealSpear ? Items::ItemStateEthereal : 0;
        info->traits = unit == Javelins ? Items::ItemTraitStackable : 0;
        return Items::Result::Success;
    };
    Unit.handleFromNative = [](const D2RL::PluginContext*, const D2RL::Native::Unit* unit,
                                D2RL::UnitHandle* handle) noexcept {
        *handle = static_cast<D2RL::UnitHandle>(reinterpret_cast<const char*>(unit) - NativeUnits);
        return HandleFails ? Units::Result::NotFound : Units::Result::Success;
    };
    Unit.rollUnitRandom = [](const D2RL::PluginContext*, D2RL::UnitHandle unit, std::uint32_t range,
                              std::uint32_t* value) noexcept {
        ++Rolls;
        RolledUnit = unit;
        *value = Roll;
        if (RollFails) return Units::Result::NotAuthoritative;  // what D2RLoader answered in My Reimagined
        return range != 100 ? Units::Result::InvalidArgument : Units::Result::Success;
    };
    Mutation.beginTransaction = [](const D2RL::PluginContext*, Mutations::TransactionHandle* transaction) noexcept {
        *transaction = 5;
        return Mutations::Result::Success;
    };
    Mutation.stageFunctionWrap = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                     const Mutations::FunctionWrapRequest* request,
                                     Mutations::OperationHandle* operation) noexcept {
        if (request->structSize != Mutations::FunctionWrapRequestSize
            || request->functionRva == RefusedRva) {
            return Mutations::Result::Conflict;
        }
        Hooked.push_back(request->functionRva);
        if (request->functionRva == 0x5590C0) Impale = reinterpret_cast<SkillDurabilityLossFn>(request->wrapper);
        if (request->functionRva == 0x315FD0) Compile = reinterpret_cast<CompileItemsTxtFn>(request->wrapper);
        *operation = request->functionRva;
        return Mutations::Result::Success;
    };
    Mutation.stageSiteHook = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                 const Mutations::SiteHookRequest* request, Mutations::OperationHandle* operation) noexcept {
        if (request->structSize != Mutations::SiteHookRequestSize || request->rva == RefusedRva
            || !CheckBytes(nullptr, request->rva, request->expectedBytes, request->expectedSize)) {
            return Mutations::Result::ExpectedBytesMismatch;
        }
        Hooked.push_back(request->rva);
        Ethereal = request->callback;
        *operation = request->rva;
        return Mutations::Result::Success;
    };
    Mutation.commit = [](const D2RL::PluginContext*, Mutations::TransactionHandle, Mutations::CommitResult*) noexcept {
        return CommitFails ? Mutations::Result::Unavailable : Mutations::Result::Success;
    };
    Mutation.cancelTransaction = [](const D2RL::PluginContext*, Mutations::TransactionHandle) noexcept {
        ++Cancels;
        return Mutations::Result::Success;
    };
    Mutation.revertTransaction = [](const D2RL::PluginContext*, Mutations::TransactionHandle) noexcept {
        ++Reverts;
        return RevertFails ? Mutations::Result::RollbackFailed : Mutations::Result::Success;
    };
    Mutation.getFunctionWrapNext = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                       Mutations::OperationHandle operation, void** next) noexcept {
        *next = NextFails ? nullptr
            : operation == 0x315FD0 ? reinterpret_cast<void*>(&NativeCompile)
                                    : reinterpret_cast<void*>(&NativeSkillLoss);
        return Mutations::Result::Success;
    };
}

auto Text(bool enabled, bool loss, int normal, int ethereal, int maximum, bool force, bool bows) -> std::string {
    const auto flag = [](bool value) { return std::string(value ? "true" : "false"); };
    return "[plugin]\nenabled = " + flag(enabled) + "\n[durability_loss]\nenabled = " + flag(loss)
        + "\nnormal_resistance_percent = " + std::to_string(normal)
        + "\nethereal_resistance_percent = " + std::to_string(ethereal)
        + "\n[ethereal]\nmax_durability_percent = " + std::to_string(maximum)
        + "\nforce_maximum_durability = " + flag(force)
        + "\n[ranged_weapons]\nbows_and_crossbows_have_durability = " + flag(bows)
        + "\n[diagnostics]\nenabled = false\n";
}

auto Start(const std::string& text) -> bool {
    ConfigText = text;
    Log.clear();
    Hooked.clear();
    Loss = nullptr;
    Ethereal = nullptr;
    Impale = nullptr;
    Compile = nullptr;
    Command = nullptr;
    Fake.exeBase = reinterpret_cast<std::uintptr_t>(Image);
    Rolls = NativeSkillLosses = Cancels = Reverts = 0;
    Mutation.serviceSize = OldLoader ? 64 : sizeof(Mutation);
    return D2RLoaderLoadPlugin(&Fake);
}

auto LossAfter(D2RL::UnitHandle item, std::uint32_t roll,
    Interactions::DurabilityLossKind kind = Interactions::DurabilityLossKind::Durability) -> std::uint32_t {
    Roll = roll;
    Interactions::DurabilityLossEvent event{};
    event.item = item;
    event.owner = Owner;
    event.kind = kind;
    event.amount = 1;
    event.current = 20;
    Loss(&Fake, &event, nullptr);
    return event.amount;
}

auto ImpaleReachesGame(D2RL::UnitHandle item, std::uint32_t roll) -> bool {
    Roll = roll;
    NativeSkillLosses = 0;
    Impale(nullptr, Native(Owner), Native(item), 50, 1);
    return NativeSkillLosses == 1;
}

// What the game stores after the site: eax / 2 + 1.
auto EtherealMaximumOf(std::uint32_t normal) -> std::int32_t {
    Mutations::SiteContext site{};
    site.rax = normal;
    Ethereal(&site, nullptr);
    return ApplyVanillaEtherealHalving(static_cast<std::int32_t>(site.rax));
}

} // namespace

int main(int argc, char** argv) {
    (void)argc, (void)argv;
    FakeServices();
    BuildImage();

    Check(Start(Text(true, false, 0, 0, 50, false, false)) && Hooked.empty() && Loss == nullptr,
        "default settings change nothing in the game");
    Check(Start(Text(false, true, 50, 50, 100, true, true)) && Hooked.empty() && Loss == nullptr,
        "the master switch turns everything off");
    Check(Start(Text(true, false, 50, 50, 50, false, false)) && Hooked.empty() && Loss == nullptr,
        "percentages do nothing while durability_loss is off");

    // DarkMaster's setup: only ethereal items wear half as often.
    Check(Start(Text(true, true, 0, 50, 50, false, false))
            && Hooked == std::vector<std::uint64_t>{0x5590C0} && Loss != nullptr,
        "loss resistance uses the listener and wraps Impale only");
    Check(LossAfter(EtherealSpear, 49) == 0 && RolledUnit == Owner, "an ethereal loss stops below 50, on the owner's seed");
    Check(LossAfter(EtherealSpear, 50) == 1, "an ethereal loss stays at 50");
    Rolls = 0;
    Check(LossAfter(NormalSpear, 0) == 1 && Rolls == 0, "a normal item at 0% never rolls");
    Check(LossAfter(Javelins, 0, Interactions::DurabilityLossKind::Quantity) == 1, "arrows and thrown weapons are left alone");
    Check(!ImpaleReachesGame(EtherealSpear, 49), "an ethereal Impale loss stops below 50");
    Check(ImpaleReachesGame(EtherealSpear, 50), "an ethereal Impale loss stays at 50 with the game's chance and amount");
    Check(ImpaleReachesGame(NormalSpear, 0), "a normal Impale loss at 0% stays the game's");

    Check(Start(Text(true, true, 100, 100, 50, false, false)) && LossAfter(NormalSpear, 99) == 0
            && !ImpaleReachesGame(NormalSpear, 99),
        "100% stops every loss, Impale too");
    Check(Rolls == 0, "100% needs no roll");
    RollFails = true;
    Check(LossAfter(NormalSpear, 99) == 0 && !ImpaleReachesGame(NormalSpear, 99), "100% holds when rolls are refused");
    RollFails = false;
    Rolls = 0;
    Check(ImpaleReachesGame(Javelins, 0) && Rolls == 0, "Impale with a stack keeps the game's quantity use");
    ItemReadFails = true;
    Check(LossAfter(NormalSpear, 0) == 1 && ImpaleReachesGame(NormalSpear, 0), "a failed item read keeps the loss");
    ItemReadFails = false, HandleFails = true;
    Check(ImpaleReachesGame(NormalSpear, 0), "a unit without a handle keeps the loss");
    HandleFails = false;
    NativeSkillLosses = 0;
    Impale(nullptr, nullptr, nullptr, 50, 1);
    Check(NativeSkillLosses == 1, "a call without units goes to the game");

    // DarkMaster's report on 2.0.0: D2RLoader refused every roll during Impale, and each hit cost durability.
    const auto refusedRolls = [](int percent, bool impale) {
        Check(Start(Text(true, true, percent, 0, 50, false, false)), "settings with refused rolls load");
        RollFails = true;
        int prevented = 0;
        for (int i = 0; i < 10'000; ++i) {
            prevented += (impale ? ImpaleReachesGame(NormalSpear, 0) : LossAfter(NormalSpear, 0) != 0) ? 0 : 1;
        }
        RollFails = false;
        return prevented;
    };
    const auto hits = refusedRolls(50, false), half = refusedRolls(50, true), most = refusedRolls(99, true);
    Check(hits > 4'700 && hits < 5'300, "refused rolls at 50% still prevent about half on hits");
    Check(half > 4'700 && half < 5'300, "refused rolls at 50% still prevent about half");
    Check(most > 9'800 && most < 10'000, "refused rolls at 99% still prevent nearly all");
    const std::string refusal = "refused a roll (result 9)";
    Check(Log.find(refusal) != std::string::npos && Log.find(refusal) == Log.rfind(refusal),
        "the first refused roll is logged once, with its result");
    D2RL::ConsoleCommandContext refusedStatus{};
    refusedStatus.plugin = &Fake;
    Printed.clear();
    Command(nullptr, &refusedStatus, nullptr);
    Check(Printed.find("refused and the plugin made: 10000 (last result 9)") != std::string::npos
            && Printed.find("active, failures 0.") != std::string::npos,
        "the status command counts refused rolls apart from failures");
    Printed.clear();

    Check(Start(Text(true, false, 0, 0, 100, false, false)) && Hooked == std::vector<std::uint64_t>{0x44351F}
            && EtherealMaximumOf(20) == 20 && EtherealMaximumOf(255) == 255 && EtherealMaximumOf(1) == 1,
        "100% keeps the normal maximum");
    Check(EtherealMaximumOf(0) == 1, "an item without durability keeps the game's value");
    Check(Start(Text(true, false, 0, 0, 200, false, false)) && EtherealMaximumOf(60) == 120 && EtherealMaximumOf(200) == 255,
        "200% doubles it, at most 255");
    Check(Start(Text(true, false, 0, 0, 25, false, false)) && EtherealMaximumOf(20) == 6, "25% of 20 is 6");
    Check(Start(Text(true, false, 0, 0, 50, true, false)) && EtherealMaximumOf(20) == 255, "the forced maximum is 255");

    Check(Start(Text(true, true, 50, 50, 75, false, true))
            && Hooked == std::vector<std::uint64_t>{0x5590C0, 0x44351F, 0x315FD0},
        "all rules together install all three hooks");

    const auto all = Text(true, true, 50, 50, 75, false, true);
    // One changed byte in a rule's code: that rule is off with a reason, the others run.
    struct Broken {
        std::uint32_t rva;
        const char* reason;
        std::vector<std::uint64_t> left;
    };
    for (const auto& broken : {Broken{0x5590D4 + 6, "for Impale is off: the game code", {0x44351F, 0x315FD0}},
             Broken{0x55880B, "for Impale is off: the game code", {0x44351F, 0x315FD0}},
             Broken{0x55880B + 17, "for Impale is off: the skill calls another function", {0x44351F, 0x315FD0}},
             Broken{0x443510 + 9, "ethereal maximum is off: the game code", {0x5590C0, 0x315FD0}},
             Broken{0x44351F, "ethereal maximum is off: the game code", {0x5590C0, 0x315FD0}},
             Broken{0x315FF0 + 1, "crossbow durability is off: the game code", {0x5590C0, 0x44351F}},
             Broken{0x300A90 + 15, "crossbow durability is off: the game function", {0x5590C0, 0x44351F}}}) {
        Image[broken.rva] ^= 0x40;
        Check(Start(all) && Hooked == broken.left && Loss != nullptr && Log.find(broken.reason) != std::string::npos,
            broken.reason);
        BuildImage();
    }
    std::memcpy(Image + 0x100000, Image + 0x443510, 39);
    Check(Start(all) && Hooked == std::vector<std::uint64_t>{0x5590C0, 0x315FD0}
            && Log.find("found 2 times") != std::string::npos,
        "code found twice is not used");
    BuildImage();

    Check(Start(all) && Compile != nullptr, "bows wrap the item table compiler");
    NativeCompiles = 0;
    Compile(1);
    Check(NativeCompiles == 1 && ItemRecords[CompiledItemNoDurabilityOffset] == 1
            && ItemRecords[CompiledItemRecordStride + CompiledItemNoDurabilityOffset] == 0
            && TypeRecords[CompiledItemTypeRepairOffset] == 0
            && TypeRecords[CompiledItemTypeRecordStride + CompiledItemTypeRepairOffset] == 1,
        "after the game compiles, the bow has durability and can be repaired; the sword is left alone");
    Compile(0);
    Check(NativeCompiles == 2 && Log.find("could not be read") != std::string::npos, "a bank without tables is reported");

    Image[0x443510] ^= 0x40;
    D2RL::ConsoleCommandContext command{};
    command.plugin = &Fake;
    Check(Start(all) && Command != nullptr, "the status command is registered");
    LossAfter(EtherealSpear, 0);
    ImpaleReachesGame(NormalSpear, 99);
    Command(nullptr, &command, nullptr);
    Check(Printed.find("normal items 1 (prevented 0), ethereal items 1 (prevented 1)") != std::string::npos
            && Printed.find("Ethereal maximum off (the game code") != std::string::npos
            && Printed.find("active, failures 0.") != std::string::npos && Log.find(Printed) != std::string::npos && LongestLine < 300,
        "the status command gives the counters and why a rule is off, also in the log");
    BuildImage();

    Check(Start(Text(true, true, 0, 50, 50, false, false) + "[d2rl]\nmatch = true\n") && Loss != nullptr,
        "a settings file from 1.2.x still loads");

    for (const auto& refused : {std::pair{0x5590C0ULL, std::vector<std::uint64_t>{0x44351F, 0x315FD0}},
             std::pair{0x44351FULL, std::vector<std::uint64_t>{0x5590C0, 0x315FD0}},
             std::pair{0x315FD0ULL, std::vector<std::uint64_t>{0x5590C0, 0x44351F}}}) {
        RefusedRva = refused.first;
        Check(Start(all) && Hooked == refused.second && Cancels == 1
                && Log.find("refused to prepare the change (result ") != std::string::npos,
            "a refused hook turns off its own rule only");
    }
    RefusedRva = 0;
    OldLoader = true;
    Check(!Start(all) && Log.find("Update to 1.4.2") != std::string::npos, "an older loader is refused with the reason");
    OldLoader = false, ListenerRefused = true;
    Check(Start(all) && Hooked.size() == 3 && Log.find("on hits is off: D2RLoader refused") != std::string::npos,
        "a refused listener turns off hits only");
    ListenerRefused = false, CommitFails = true;
    Check(Start(all) && Cancels == 3 && Loss != nullptr && Log.find("refused the change (result 8") != std::string::npos,
        "refused commits are cancelled, with the result in the log");
    CommitFails = false, NextFails = true;
    Check(Start(all) && Reverts == 2, "a wrap without a next function is reverted");
    RevertFails = true;
    Check(!Start(all), "a wrap that cannot be taken out stops the load");
    NextFails = RevertFails = false;
    Check(!Start("[plugin]\nenabled = maybe\n") && Hooked.empty(), "a bad settings file loads nothing");

    std::printf("%d failure(s)\n", Failures);
    return Failures == 0 ? 0 : 1;
}
