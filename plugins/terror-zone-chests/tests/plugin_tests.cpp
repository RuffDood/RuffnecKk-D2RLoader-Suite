// Loads the plugin through its real exports against a fake D2RLoader and a fake game image, then rolls chests.
#include "../src/plugin.cpp"

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace dt = D2RL::DataTables;
namespace World = D2RL::World;
using namespace RuffnecKk::TerrorZoneChests;

constexpr D2RL::UnitHandle Chest = 1, NoLevel = 2;
constexpr std::uint32_t FirstHell = 40, LastHell = 54, OtherClass = 60;  // HellChests[i] is row FirstHell + i
constexpr std::int32_t DarkWood = 5, TargetPicks = 5, OwnPicks = 4;

int failures = 0;
void Check(bool ok, const char* what) {
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

// The game: an image with the signature once, whose function start jumps to InTerror as a hooked one would.
bool terrorized = true;
std::int32_t askedLevel = 0;
bool __fastcall InTerror(D2RL::Native::Game*, std::int32_t level) noexcept {
    askedLevel = level;
    return terrorized;
}

constexpr std::size_t CodeAt = 0x1000, CodeSize = 0x1000, FirstAt = 0x100, SecondAt = 0x800;
struct Image {
    std::uint8_t* bytes = static_cast<std::uint8_t*>(
        VirtualAlloc(nullptr, CodeAt + CodeSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    Image() {
        auto& dos = *reinterpret_cast<IMAGE_DOS_HEADER*>(bytes);
        dos.e_magic = IMAGE_DOS_SIGNATURE;
        dos.e_lfanew = 0x80;
        auto& nt = *reinterpret_cast<IMAGE_NT_HEADERS64*>(bytes + 0x80);
        nt.Signature = IMAGE_NT_SIGNATURE;
        nt.FileHeader.NumberOfSections = 1;
        nt.FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
        auto& section = *IMAGE_FIRST_SECTION(&nt);
        section.VirtualAddress = CodeAt;
        section.Misc.VirtualSize = CodeSize;
        section.Characteristics = IMAGE_SCN_MEM_EXECUTE;
    }
    ~Image() { VirtualFree(bytes, 0, MEM_RELEASE); }
    Image(const Image&) = delete;
    auto operator=(const Image&) -> Image& = delete;
    auto Function(std::size_t at) -> std::uint8_t* {
        std::uint8_t* const start = bytes + CodeAt + at;
        std::copy(Prologue.begin(), Prologue.end(), start);
        std::transform(Body.begin(), Body.end(), start + Prologue.size(),
                       [](std::int16_t b) { return static_cast<std::uint8_t>(b == Any ? 0x11 : b); });
        return start;
    }
    void Hook(std::uint8_t* start) {
        const std::uint8_t jump[6] = {0xFF, 0x25, 0, 0, 0, 0};
        const auto target = &InTerror;
        std::memcpy(start, jump, sizeof(jump));
        std::memcpy(start + sizeof(jump), &target, sizeof(target));
    }
    auto Base() const { return reinterpret_cast<std::uintptr_t>(bytes); }
};

// D2RLoader: the three services and the log.
std::vector<std::string> infos, warnings, errors;
void __cdecl OnInfo(const D2RL::PluginContext*, const char* text) noexcept { infos.emplace_back(text); }
void __cdecl OnWarn(const D2RL::PluginContext*, const char* text) noexcept { warnings.emplace_back(text); }
void __cdecl OnError(const D2RL::PluginContext*, const char* text) noexcept { errors.emplace_back(text); }

D2RL::WorldService world{};
D2RL::UnitService units{};
D2RL::DataTableService tables{};
D2RL::ServiceId missing{};  // this service is not offered
bool haveInfo = true, haveUnit = true, haveGame = true, acceptListener = true;
const char* missingRow = nullptr;  // this TreasureClassEx row does not exist
std::uint32_t rowSize = ClassRowSize;
auto tableResult = dt::Result::Success;  // anything else: the tables cannot be read
std::uint8_t row[ClassRowSize]{}, native[8]{};
World::TreasureRollCallback callback = nullptr;
int removed = 0;

auto __cdecl Query(const D2RL::PluginContext*, D2RL::ServiceId id, std::uint32_t, const void** service) noexcept
    -> D2RL::ServiceQueryResult {
    *service = id == missing                       ? nullptr
               : id == D2RL::WorldService::Id     ? static_cast<const void*>(&world)
               : id == D2RL::UnitService::Id      ? static_cast<const void*>(&units)
               : id == D2RL::DataTableService::Id ? static_cast<const void*>(&tables)
                                                  : nullptr;
    return *service != nullptr ? D2RL::ServiceQueryResult::Success : D2RL::ServiceQueryResult::UnknownService;
}
auto __cdecl Register(const D2RL::PluginContext*, const World::TreasureRollListenerRegistration* registration,
                      World::ListenerHandle* handle) noexcept -> World::Result {
    if (!acceptListener || registration->structSize != World::TreasureRollListenerRegistrationSize) {
        return World::Result::InvalidArgument;
    }
    callback = registration->callback;
    *handle = World::ListenerHandle{7};
    return World::Result::Success;
}
auto __cdecl Unregister(const D2RL::PluginContext*, World::ListenerHandle handle) noexcept -> World::Result {
    removed += handle == World::ListenerHandle{7} ? 1 : 0;
    return World::Result::Success;
}
auto __cdecl UnitInfo(const D2RL::PluginContext*, D2RL::UnitHandle unit, D2RL::Units::UnitInfo* info) noexcept
    -> D2RL::Units::Result {
    if (!haveInfo) {
        return D2RL::Units::Result::StaleHandle;
    }
    info->levelId = unit == NoLevel ? 0 : DarkWood;
    info->bank = dt::Bank::Rotw;
    return D2RL::Units::Result::Success;
}
auto __cdecl NativeUnit(const D2RL::PluginContext* context, D2RL::UnitHandle, D2RL::Units::NativeUnitCallback visit,
                        void* user) noexcept -> D2RL::Units::Result {
    if (!haveUnit) {
        return D2RL::Units::Result::NotFound;
    }
    visit(context, haveGame ? reinterpret_cast<D2RL::Native::Game*>(native) : nullptr, reinterpret_cast<D2RL::Native::Unit*>(native), user);
    return D2RL::Units::Result::Success;
}
auto __cdecl ByName(const D2RL::PluginContext*, dt::Bank bank, dt::TableId table, const char* name,
                    dt::RowView* view) noexcept -> dt::Result {
    if (tableResult != dt::Result::Success) {
        return tableResult;
    }
    if (bank != dt::Bank::Rotw || table != dt::TableId::TreasureClasses ||
        (missingRow != nullptr && std::strcmp(name, missingRow) == 0)) {
        return dt::Result::NotFound;
    }
    for (std::uint32_t i = 0; i < std::size(HellChests); ++i) {
        if (std::strcmp(name, HellChests[i]) == 0) {
            view->row = row;
            view->rowSize = rowSize;
            view->rowIndex = FirstHell + i;
            return dt::Result::Success;
        }
    }
    return dt::Result::NotFound;
}

D2RL::PluginApi api{};
D2RL::PluginContext context{};

auto Load(const Image& image) -> bool {
    infos.clear();
    warnings.clear();
    errors.clear();
    callback = nullptr;
    context.exeBase = image.Base();
    return D2RLoaderLoadPlugin(&context);
}
// Load refused: nothing registered, and one error whose text names the reason.
auto Refused(const Image& image, const char* reason) -> bool {
    return !Load(image) && callback == nullptr && errors.size() == 1 && errors[0].find(reason) != std::string::npos;
}

struct RollOptions {
    World::TreasureSource source = World::TreasureSource::Chest;
    D2RL::UnitHandle unit = Chest;
    World::TreasureRollAction action = World::TreasureRollAction::Native;
    std::uint32_t eventClass = 0;  // 0: the decision's class
};
auto Roll(std::uint32_t treasureClass, RollOptions options = {}) -> World::TreasureRollDecision {
    const World::TreasureRollEvent event{
        .structSize = World::TreasureRollEventSize, .source = options.source, .unit = options.unit,
        .treasureClass = options.eventClass != 0 ? options.eventClass : treasureClass, .itemLevel = 96,
        .picks = OwnPicks, .itemLimit = 6};
    World::TreasureRollDecision decision{
        .structSize = World::TreasureRollDecisionSize, .action = options.action, .treasureClass = treasureClass,
        .picks = OwnPicks, .itemLimit = 6};
    (void)callback(&context, &event, &decision, nullptr);
    return decision;
}
auto Is(const World::TreasureRollDecision& decision, std::uint32_t treasureClass, std::int32_t picks) -> bool {
    return decision.treasureClass == treasureClass && decision.picks == picks && decision.itemLimit == 6;
}
auto Kept(std::uint32_t treasureClass, RollOptions options = {}) -> bool {
    const auto decision = Roll(treasureClass, options);
    return Is(decision, treasureClass, OwnPicks) && decision.action == options.action;
}

}  // namespace

auto main() -> int {
    api.apiSize = D2RL::PluginApiFullSize;
    api.logInfo = OnInfo;
    api.logWarn = OnWarn;
    api.logError = OnError;
    api.queryService = Query;
    context.contextSize = sizeof(context);
    context.abiVersion = D2RL_PLUGIN_ABI_VERSION;
    context.api = &api;
    context.buildName = "TestBuild";
    world.serviceSize = sizeof(world);
    world.serviceVersion = D2RL::WorldService::AbiVersion;
    world.registerTreasureRollListener = Register;
    world.unregisterTreasureRollListener = Unregister;
    units.serviceSize = sizeof(units);
    units.serviceVersion = D2RL::UnitService::AbiVersion;
    units.getUnitInfo = UnitInfo;
    units.withNativeUnit = NativeUnit;
    tables.serviceSize = sizeof(tables);
    tables.serviceVersion = D2RL::DataTableService::AbiVersion;
    tables.findRowByName = ByName;
    std::memcpy(row + PicksOffset, &TargetPicks, sizeof(TargetPicks));

    const auto* const info = D2RLoaderGetPluginInfo();
    Check(info->abiVersion == 5 && D2RL::HasValidPluginRole(info->flags) && D2RL::HasOnlyKnownPluginFlags(info->flags),
          "the plugin info is valid for ABI 5");

    // The signature.
    Image none, once, twice, strange;
    std::uint8_t* const function = once.Function(FirstAt);
    Check(FindInTerrorZone(once.Base()) == reinterpret_cast<InTerrorZoneFn>(function), "one match is found at its start");
    once.Hook(function);
    Check(FindInTerrorZone(once.Base()) == reinterpret_cast<InTerrorZoneFn>(function), "a hooked start is accepted");
    Image relative;
    std::uint8_t* const relativeStart = relative.Function(FirstAt);
    relativeStart[0] = 0xE9;
    Check(FindInTerrorZone(relative.Base()) == reinterpret_cast<InTerrorZoneFn>(relativeStart),
          "a start hooked with a relative jump is accepted");
    twice.Function(FirstAt);
    twice.Function(SecondAt);
    strange.Function(FirstAt)[0] = 0x90;

    // Load refusals.
    Check(Refused(none, "was not found"), "no match: off, with the reason");
    Check(Refused(twice, "was not found"), "two matches: off, with the reason");
    Check(Refused(strange, "was not found"), "an unknown function start: off, with the reason");
    missing = D2RL::WorldService::Id;
    Check(Refused(once, "treasure roll listener"), "no world service: off, with the reason");
    missing = D2RL::UnitService::Id;
    Check(Refused(once, "unit service"), "no unit service: off, with the reason");
    missing = D2RL::DataTableService::Id;
    Check(Refused(once, "data table service"), "no data table service: off, with the reason");
    missing = {};
    world.serviceSize = D2RL::WorldServiceRegisterTreasureRollListenerFieldEnd - 1;
    Check(Refused(once, "treasure roll listener"), "an older world service: off, with the reason");
    world.serviceSize = sizeof(world);
    units.serviceSize = D2RL::UnitServiceWithNativeUnitFieldEnd - 1;
    Check(Refused(once, "unit service"), "an older unit service: off, with the reason");
    units.serviceSize = sizeof(units);
    tables.serviceSize = D2RL::DataTableServiceFindRowByNameFieldEnd - 1;
    Check(Refused(once, "data table service"), "an older data table service: off, with the reason");
    tables.serviceSize = sizeof(tables);
    acceptListener = false;
    Check(Refused(once, "refused"), "a refused listener: off, with the reason");
    acceptListener = true;
    Check(!D2RLoaderLoadPlugin(nullptr), "no context: refused");

    // The rule.
    Check(Load(once) && callback != nullptr && errors.empty() && infos.size() == 2 &&
              infos[0].find("build-name=TestBuild;") != std::string::npos && infos[1].find("is on.") != std::string::npos,
          "the plugin loads, names the game build and says it is on");
    bool all = true;
    for (std::uint32_t tc = FirstHell; tc < LastHell; ++tc) {
        all = all && Is(Roll(tc), LastHell, TargetPicks);
    }
    Check(all, "terrorized: all 14 lower Hell chest classes roll Act 5 (H) Chest C with its own Picks");
    Check(askedLevel == DarkWood, "the game is asked about the chest's own level");
    Check(infos.size() == 3, "the first swap is logged once");
    Check(Kept(LastHell), "Act 5 (H) Chest C itself is left alone");
    Check(Kept(OtherClass), "a class outside the Hell act chests is left alone");
    Check(Kept(OtherClass, {.eventClass = FirstHell}), "another plugin's earlier change to the roll is respected");
    Check(Kept(FirstHell, {.source = World::TreasureSource::Quest}), "a quest roll is left alone");
    Check(Kept(FirstHell, {.source = World::TreasureSource::Monster}), "a monster's roll is left alone");
    Check(Kept(FirstHell, {.source = World::TreasureSource::Plugin}), "a plugin's roll is left alone");
    Check(Kept(FirstHell, {.action = World::TreasureRollAction::Skip}), "a roll another listener skips stays skipped");
    terrorized = false;
    Check(Kept(FirstHell), "a zone that is not terrorized is left alone");
    terrorized = true;
    Check(warnings.empty(), "none of these cases warns");

    // Runtime failures: the chest keeps its own loot and the log says why, once per load.
    const auto keptWithOneWarning = [&](const char* text, RollOptions options = {}) {
        D2RLoaderUnloadPlugin();
        return Load(once) && Kept(FirstHell, options) && Kept(FirstHell, options) && warnings.size() == 1 &&
               warnings[0].find(text) != std::string::npos;
    };
    haveInfo = false;
    Check(keptWithOneWarning("could not be read"), "a chest without unit info is left alone and warns once");
    haveInfo = true;
    Check(keptWithOneWarning("could not be read", {.unit = NoLevel}), "a chest with no level is left alone and warns once");
    haveUnit = false;
    Check(keptWithOneWarning("could not be read"), "a chest that cannot be found is left alone and warns once");
    haveUnit = true;
    haveGame = false;
    Check(keptWithOneWarning("could not be read"), "a chest without a host game is left alone and warns once");
    haveGame = true;
    tableResult = dt::Result::Busy;
    Check(keptWithOneWarning("TreasureClassEx could not be read (result 6)"),
          "tables that are reloading leave chests alone and are not reported as a missing row");
    tableResult = dt::Result::Success;
    missingRow = HellChests[0];
    Check(Is(Roll(FirstHell + 1), LastHell, TargetPicks) && warnings.size() == 2 &&
              warnings[1].find(HellChests[0]) != std::string::npos,
          "once the tables are back, chests swap and a renamed row is still named");
    missingRow = TerrorChest;
    Check(keptWithOneWarning("no usable"), "a missing target class leaves chests alone and warns once");
    missingRow = HellChests[0];
    Check(keptWithOneWarning(HellChests[0]), "a renamed Hell chest row is left alone and named in one warning");
    Check(Is(Roll(FirstHell + 1), LastHell, TargetPicks), "the other Hell chest rows still swap");
    missingRow = nullptr;
    rowSize = ClassRowSize + 8;
    Check(keptWithOneWarning("no usable"), "a changed row layout leaves chests alone and warns once");
    removed = 0;
    D2RLoaderUnloadPlugin();
    Check(removed == 1, "unload removes the listener");

    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
