// The plugin against fake SDK services: which losses stop, what Impale does, what the ethereal hook writes, and what a
// bad loader or settings file does.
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

std::string ConfigText, Log;
std::uint32_t Roll = 0, Rolls = 0, NativeSkillLosses = 0, Cancels = 0, Reverts = 0;
D2RL::UnitHandle RolledUnit = 0;
bool RollFails = false, ItemReadFails = false, HandleFails = false, OldLoader = false, CommitFails = false,
     NextFails = false, ListenerRefused = false;
std::uint64_t WrongBytesRva = 0;
Interactions::DurabilityLossCallback Loss = nullptr;
Mutations::SiteHookCallback Ethereal = nullptr;
SkillDurabilityLossFn Impale = nullptr;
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

auto CheckBytes(const D2RL::PluginContext*, std::uint64_t rva, const void*, std::uint32_t) noexcept -> bool {
    return rva != WrongBytesRva;
}

const D2RL::PluginApi Api{.apiSize = D2RL::PluginApiSize, .logInfo = AddLog, .logWarn = AddLog, .logError = AddLog,
    .readConfig = ReadText, .checkExpectedBytes = CheckBytes, .queryService = Find};
const D2RL::PluginContext Fake{.contextSize = D2RL::PluginContextSize, .api = &Api, .exeBase = 0x140000000};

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
        return RollFails || range != 100 ? Units::Result::Unavailable : Units::Result::Success;
    };
    Mutation.beginTransaction = [](const D2RL::PluginContext*, Mutations::TransactionHandle* transaction) noexcept {
        *transaction = 5;
        return Mutations::Result::Success;
    };
    Mutation.stageFunctionWrap = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                     const Mutations::FunctionWrapRequest* request,
                                     Mutations::OperationHandle* operation) noexcept {
        Hooked.push_back(request->functionRva);
        if (request->functionRva == 0x5590C0) Impale = reinterpret_cast<SkillDurabilityLossFn>(request->wrapper);
        *operation = request->functionRva;
        return Mutations::Result::Success;
    };
    Mutation.stageSiteHook = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                 const Mutations::SiteHookRequest* request, Mutations::OperationHandle* operation) noexcept {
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
        return Mutations::Result::Success;
    };
    Mutation.getFunctionWrapNext = [](const D2RL::PluginContext*, Mutations::TransactionHandle,
                                       Mutations::OperationHandle, void** next) noexcept {
        *next = NextFails ? nullptr : reinterpret_cast<void*>(&NativeSkillLoss);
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
    Rolls = 0;
    Check(ImpaleReachesGame(Javelins, 0) && Rolls == 0, "Impale with a stack keeps the game's quantity use");
    RollFails = true;
    Check(LossAfter(NormalSpear, 0) == 1 && ImpaleReachesGame(NormalSpear, 0), "a failed roll keeps the loss");
    RollFails = false, ItemReadFails = true;
    Check(LossAfter(NormalSpear, 0) == 1 && ImpaleReachesGame(NormalSpear, 0), "a failed item read keeps the loss");
    ItemReadFails = false, HandleFails = true;
    Check(ImpaleReachesGame(NormalSpear, 0), "a unit without a handle keeps the loss");
    HandleFails = false;
    NativeSkillLosses = 0;
    Impale(nullptr, nullptr, nullptr, 50, 1);
    Check(NativeSkillLosses == 1, "a call without units goes to the game");

    Check(Start(Text(true, false, 0, 0, 100, false, false)) && Hooked == std::vector<std::uint64_t>{0x44351F}
            && EtherealMaximumOf(20) == 20 && EtherealMaximumOf(255) == 255 && EtherealMaximumOf(1) == 1,
        "100% keeps the normal maximum");
    Check(EtherealMaximumOf(0) == 1, "an item without durability keeps the game's value");
    Check(Start(Text(true, false, 0, 0, 200, false, false)) && EtherealMaximumOf(60) == 120 && EtherealMaximumOf(200) == 255,
        "200% doubles it, at most 255");
    Check(Start(Text(true, false, 0, 0, 25, false, false)) && EtherealMaximumOf(20) == 6, "25% of 20 is 6");
    Check(Start(Text(true, false, 0, 0, 50, true, false)) && EtherealMaximumOf(20) == 255, "the forced maximum is 255");

    Check(Start(Text(true, true, 50, 50, 75, false, true))
            && Hooked == std::vector<std::uint64_t>{0x5590C0, 0x315FD0, 0x44351F},
        "all rules together install all three hooks");

    const auto all = Text(true, true, 50, 50, 75, false, true);
    for (const auto rva : {0x55880BULL, 0x5590D4ULL, 0x443525ULL, 0x315FF0ULL, 0x300A90ULL}) {
        WrongBytesRva = rva;
        Check(!Start(all) && Hooked.empty() && Loss == nullptr, "changed game code installs nothing");
    }
    WrongBytesRva = 0x315FF0;
    Check(Start(Text(true, true, 50, 50, 50, false, false)), "changed code of an unused rule does not matter");
    WrongBytesRva = 0;
    OldLoader = true;
    Check(!Start(all) && Log.find("Update to 1.4.2") != std::string::npos, "an older loader is refused with the reason");
    OldLoader = false, ListenerRefused = true;
    Check(!Start(all) && Hooked.empty(), "a refused listener leaves the game code alone");
    ListenerRefused = false, CommitFails = true;
    Check(!Start(all) && Cancels == 1, "a refused commit is cancelled");
    CommitFails = false, NextFails = true;
    Check(!Start(all) && Reverts == 1, "a wrap without a next function is reverted");
    NextFails = false;
    Check(!Start("[plugin]\nenabled = maybe\n") && Hooked.empty(), "a bad settings file loads nothing");

    std::printf("%d failure(s)\n", Failures);
    return Failures == 0 ? 0 : 1;
}
