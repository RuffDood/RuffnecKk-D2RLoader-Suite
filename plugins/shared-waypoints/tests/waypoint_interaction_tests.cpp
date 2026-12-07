#include "plugin.cpp"

#include <stdexcept>
#include <vector>

namespace {
std::uint16_t nextDiscovery{};
WaypointMask published{};

template <typename T>
void set(void* address, std::size_t offset, T value)
{
    std::memcpy(static_cast<std::byte*>(address) + offset, &value, sizeof(value));
}

struct CompiledTables {
    static constexpr std::size_t levelCount = 140;
    std::array<std::byte, 5 * actInfoRowSize> menu{};
    std::array<std::byte, levelCount * levelsRowSize> levels{};
    std::array<std::byte, levelCount * levelDefsRowSize> definitions{};

#ifdef SHARED_WAYPOINTS_GENERAL
    explicit CompiledTables(bool custom = false)
#else
    explicit CompiledTables(bool custom = true)
#endif
    {
        for (std::size_t level = 0; level < levelCount; ++level) {
            set(levels.data() + level * levelsRowSize, levelsWaypoint, std::uint8_t{255});
        }
        std::array<std::array<int, 9>, 5> menuLevels{{
            {1, 3, 4, 5, 6, 27, 29, 32, 35},
            {40, 48, 42, 57, 43, 44, 52, 74, 46},
            {75, 76, 77, 78, 79, 80, 81, 83, 101},
            {103, 106, 107, -1, -1, -1, -1, -1, -1},
            {109, 111, 112, 113, 115, 123, 117, 118, 129},
        }};
        if (custom) {
            menuLevels[3][3] = 39;
            menuLevels[4] = {109, 111, 112, 113, 123, 117, 118, 129, 138};
        }
        for (std::uint8_t act = 0; act < menuLevels.size(); ++act) {
            for (std::size_t entry = 0; entry < menuLevels[act].size(); ++entry) {
                const auto level = menuLevels[act][entry];
                set(menu.data() + act * actInfoRowSize, actInfoWaypoints + entry * 4, level);
            }
        }
        const auto slotCount = custom ? levelForSlot.size() : vanillaSlotCount;
        for (std::uint8_t slot = 0; slot < slotCount; ++slot) {
            const auto level = levelForSlot[slot];
            const auto act = slot < 27 ? slot / 9 : slot < 30 ? 3 : slot == 39 ? 0 : 4;
            set(levels.data() + level * levelsRowSize, levelsAct, static_cast<std::uint8_t>(act));
            set(levels.data() + level * levelsRowSize, levelsWaypoint, slot);
        }
        if (custom) {
            set(definitions.data() + 39 * levelDefsRowSize, levelDefsQuestFlag, 26u);
            set(definitions.data() + 39 * levelDefsRowSize, levelDefsQuestFlagEx, 40u);
        }
        for (const auto& [level, quest] : {std::pair{46, 13u}, {52, 11u}, {74, 11u}, {101, 18u}, {129, 39u}}) {
            set(definitions.data() + level * levelDefsRowSize, levelDefsQuestFlag, quest);
            set(definitions.data() + level * levelDefsRowSize, levelDefsQuestFlagEx, quest);
        }
    }
};

CompiledTables compiled;

D2RL::DataTables::Result __cdecl fakeTable(
    const D2RL::PluginContext*, D2RL::DataTables::Bank bank, D2RL::DataTables::TableId table,
    D2RL::DataTables::TableView* view) noexcept
{
    using namespace D2RL::DataTables;
    if (bank != Bank::Rotw) return Result::Unavailable;
    view->revision = 1;
    switch (table) {
    case TableId::ActInfo:
        view->rows = compiled.menu.data();
        view->rowCount = 5;
        view->rowSize = actInfoRowSize;
        break;
    case TableId::Levels:
        view->rows = compiled.levels.data();
        view->rowCount = CompiledTables::levelCount;
        view->rowSize = levelsRowSize;
        break;
    case TableId::LevelDefs:
        view->rows = compiled.definitions.data();
        view->rowCount = CompiledTables::levelCount;
        view->rowSize = levelDefsRowSize;
        break;
    default:
        return Result::Unavailable;
    }
    return Result::Success;
}

const D2RL::DataTableServiceV1 fixtureTables{
    .serviceSize = D2RL::DataTableServiceV1Size,
    .serviceVersion = D2RL::DataTableServiceV1Version,
    .getTable = fakeTable,
};

int __fastcall fakeOperate(void* operation, int argument) noexcept
{
    const auto game = field<void*>(operation, 0);
    const auto player = field<void*>(operation, 0x10);
    const auto data = field<void*>(player, 0x10);
    const auto difficulty = field<std::uint8_t>(game, 0x104);
    const auto flags = field<void*>(data, 0x58 + difficulty * sizeof(void*));
    published = field<WaypointMask>(flags, 2) | (WaypointMask{1} << nextDiscovery);
    set(flags, 2, published);
    return argument;
}

void* __fastcall fakeGetClient(void* player)
{
    return field<void*>(field<void*>(player, 0x10), 0xf0);
}

int __fastcall fakeLookup(std::uint8_t bank, int level, std::uint16_t* slot)
{
    if (bank != modernWaypointBank || level < 0
        || static_cast<std::size_t>(level) >= CompiledTables::levelCount) return 0;
    const auto waypoint = field<std::uint8_t>(compiled.levels.data() + level * levelsRowSize, levelsWaypoint);
    if (waypoint == 255) return 0;
    *slot = waypoint;
    return 1;
}

template <typename Fn>
void stub(std::byte* image, std::uint64_t rva, Fn function)
{
    std::uint8_t code[]{0x48, 0xb8, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xe0};
    const auto target = reinterpret_cast<std::uintptr_t>(function);
    std::memcpy(code + 2, &target, sizeof(target));
    std::memcpy(image + rva, code, sizeof(code));
    DWORD protection{};
    if (!VirtualProtect(image + rva, sizeof(code), PAGE_EXECUTE_READ, &protection)
        || !FlushInstructionCache(GetCurrentProcess(), image + rva, sizeof(code))) {
        throw std::runtime_error("Cannot initialize fixture.");
    }
}
} // namespace

int main()
{
    auto* image = static_cast<std::byte*>(
        VirtualAlloc(nullptr, maskTable + 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!image) return 1;
    stub(image, n::getClientRva, fakeGetClient);
    stub(image, n::lookupRva, fakeLookup);
    for (unsigned slot = 0; slot < levelForSlot.size(); ++slot) {
        set(image + maskTable, slot * 4, static_cast<std::uint16_t>(slot / 16 + 1));
        set(image + maskTable, slot * 4 + 2, static_cast<std::uint16_t>(1u << (slot % 16)));
    }
    D2RL::PluginContext sdk{};
    sdk.exeBase = reinterpret_cast<std::uintptr_t>(image);
    context = &sdk;
    original = fakeOperate;
    active = true;
    dataTables = &fixtureTables;

    profile = std::filesystem::current_path()
        / (L"interaction-" + std::to_wstring(GetCurrentProcessId())
           + L"-" + std::to_wstring(GetTickCount64()));
    if (!std::filesystem::create_directory(profile)) return 2;

    std::array<std::byte, 0x108> game{};
    std::array<std::byte, 0x18> operation{}, player{};
    std::array<std::byte, 0xf8> data{};
    std::array<std::byte, 0x10> client{}, normal{}, nightmare{};
    set(operation.data(), 0, game.data());
    set(game.data(), 0x101, std::uint8_t{3});
    set(game.data(), 0x106, std::uint8_t{3});
    set(operation.data(), 8, game.data()); // Non-null object, unused by the fixture.
    set(operation.data(), 0x10, player.data());
    set(player.data(), 0x10, data.data());
    set(data.data(), 0xf0, client.data());
    set(data.data(), 0x58, normal.data());
    set(data.data(), 0x60, nightmare.data());
    set(normal.data(), 0, waypointRecordVersion);
    set(nightmare.data(), 0, waypointRecordVersion);

    constexpr auto coldPlains = WaypointMask{1} << 1;
    constexpr auto laterAct = WaypointMask{1} << 10;
    constexpr auto actTwoTown = WaypointMask{1} << 9;
    set(normal.data(), 2, 1 | actTwoTown | laterAct);
    nextDiscovery = 1;
    if (operate(operation.data(), 1) != 1 || !(published & coldPlains)) return 3;

    set(normal.data(), 2, WaypointMask{1});
    nextDiscovery = 0;
    if (operate(operation.data(), 1) != 1 || published != (1 | coldPlains)) return 4;

    set(normal.data(), 2, 1 | actTwoTown);
    if (operate(operation.data(), 1) != 1
        || published != (1 | coldPlains | actTwoTown | laterAct)) return 5;

    set(normal.data(), 2, WaypointMask{1});
    set(client.data(), 0x0e, hardcoreStatus);
    if (operate(operation.data(), 1) != 1 || published != 1) return 6;

    // An ever-dead Softcore character keeps the dead bit and still inherits.
    set(client.data(), 0x0e, deadStatus);
    if (operate(operation.data(), 1) != 1 || published != (1 | coldPlains)) return 12;

    set(normal.data(), 2, WaypointMask{1});
    set(client.data(), 0x0e, std::uint16_t{0});
    set(game.data(), 0x104, std::uint8_t{1});
    if (operate(operation.data(), 1) != 1 || published != 1) return 7;

    set(game.data(), 0x104, std::uint8_t{0});
    for (const auto mode : {0, 1, 2, 4}) {
        set(game.data(), 0x101, static_cast<std::uint8_t>(mode));
        if (operate(operation.data(), 1) != 1 || published != 1) return 8;
    }

#ifdef SHARED_WAYPOINTS_GENERAL
    const auto fixtureRoot = profile.parent_path()
        / (profile.filename().wstring() + L"-profiles");
    const auto firstPackage = fixtureRoot / L"first.mpq";
    const auto secondPackage = fixtureRoot / L"second.mpq";
    const auto expectedProfile = fixtureRoot / L"mods" / L"FirstSaves";
    const auto expectedOtherProfile = fixtureRoot / L"mods" / L"SecondSaves";
    for (const auto& path : {firstPackage, secondPackage, expectedProfile, expectedOtherProfile}) {
        if (!std::filesystem::create_directories(path)) return 9;
    }
    std::ofstream(firstPackage / L"modinfo.json") << R"({"savepath":"FirstSaves/"})";
    std::ofstream(secondPackage / L"modinfo.json") << R"({"savepath":"SecondSaves"})";
    const auto existingProfile = resolveSaveFolder(fixtureRoot, firstPackage);
    const auto otherProfile = resolveSaveFolder(fixtureRoot, secondPackage);
    if (existingProfile != expectedProfile || otherProfile != expectedOtherProfile) return 10;

    const auto oldFixtureProfile = profile;
    profile = existingProfile;
    set(game.data(), 0x101, offlineGameMode);
    set(normal.data(), 2, 1 | actTwoTown | laterAct | coldPlains);
    if (operate(operation.data(), 1) != 1) return 11;
    profile = otherProfile;
    set(normal.data(), 2, WaypointMask{1});
    if (operate(operation.data(), 1) != 1 || published != 1) return 12;
    profile = existingProfile;
    if (operate(operation.data(), 1) != 1 || published != (1 | coldPlains)) return 13;

    std::ofstream(secondPackage / L"modinfo.json") << R"({"savepath":"../FirstSaves"})";
    if (!resolveSaveFolder(fixtureRoot, secondPackage).empty()) return 14;

    // D2R creates a profile's save folder after plugins load, so a first
    // launch must resolve the folder before it exists.
    std::ofstream(secondPackage / L"modinfo.json") << R"({"savepath":"LaterSaves/"})";
    if (resolveSaveFolder(fixtureRoot, secondPackage) != fixtureRoot / L"mods" / L"LaterSaves") return 53;
    const auto freshRoot = fixtureRoot / L"fresh-root";
    if (resolveSaveFolder(freshRoot, secondPackage) != freshRoot / L"mods" / L"LaterSaves") return 54;
    if (resolveSaveFolder(freshRoot, {}) != freshRoot) return 55;
    std::ofstream(fixtureRoot / L"mods" / L"LaterSaves") << "not a folder";
    if (!resolveSaveFolder(fixtureRoot, secondPackage).empty()) return 56;

    constexpr auto hallsOfPain = WaypointMask{1} << 35;
    constexpr auto harrogath = WaypointMask{1} << 30;
    if (vanillaEligible(vanillaSlots) & hallsOfPain) return 15;
    constexpr auto reachedHarrogath = 1 | actTwoTown | (WaypointMask{1} << 18)
        | (WaypointMask{1} << 27) | harrogath;
    set(normal.data(), 2, reachedHarrogath);
    if (!mergePersistent(existingProfile, WaypointLayout::vanilla, CharacterMode::softcore,
                         Difficulty::normal, hallsOfPain, 0)) return 16;
    if (operate(operation.data(), 1) != 1 || published != (reachedHarrogath | coldPlains | laterAct)) return 17;

    // Keep the native mapping unchanged while making the live compiled data
    // disagree with the admitted layout. The ordinary interaction must run.
    set(normal.data(), 2, WaypointMask{1});
    set(compiled.menu.data(), actInfoWaypoints + 4, 4);
    if (operate(operation.data(), 1) != 1 || published != 1) return 18;
    set(compiled.menu.data(), actInfoWaypoints + 4, 3);
    set(compiled.definitions.data() + 3 * levelDefsRowSize, levelDefsQuestFlagEx, 99u);
    if (operate(operation.data(), 1) != 1 || published != 1) return 19;
    set(compiled.definitions.data() + 3 * levelDefsRowSize, levelDefsQuestFlagEx, 0u);
    set(compiled.levels.data() + 3 * levelsRowSize, levelsAct, std::uint8_t{1});
    if (operate(operation.data(), 1) != 1 || published != 1) return 20;
    set(compiled.levels.data() + 3 * levelsRowSize, levelsAct, std::uint8_t{0});
    set(compiled.levels.data() + 138 * levelsRowSize, levelsWaypoint, std::uint8_t{39});
    if (operate(operation.data(), 1) != 1 || published != 1) return 21;
    set(compiled.levels.data() + 138 * levelsRowSize, levelsWaypoint, std::uint8_t{255});
    if (operate(operation.data(), 1) != 1 || published != (1 | coldPlains)) return 22;

    constexpr auto stonyField = WaypointMask{1} << 2;
    constexpr auto customWaypoints = (WaypointMask{1} << 39) | (WaypointMask{1} << 40);
    const auto vanillaLedger = profile / L"RuffnecKk.SharedWaypoints.Vanilla39.dat";
    const auto dedicatedLedger = profile / L"RuffnecKk.SharedWaypoints.dat";
    const auto customLedger = profile / L"RuffnecKk.SharedWaypoints.Reimagined41.dat";
    const auto ledgerBytes = [](const auto& path) {
        std::ifstream file(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    };
    const auto vanillaBefore = ledgerBytes(vanillaLedger);
    if (vanillaBefore.size() != 56 || !vanillaBefore.starts_with("RKSWPV01")) return 43;
    auto dedicatedBefore = vanillaBefore;
    dedicatedBefore.replace(0, 8, "RKSWPR01");
    std::ofstream(dedicatedLedger, std::ios::binary) << dedicatedBefore;

    compiled = CompiledTables(true);
    set(normal.data(), 2, reachedHarrogath);
    if (operate(operation.data(), 1) != 1 || published != reachedHarrogath) return 40;

    set(normal.data(), 2, reachedHarrogath | customWaypoints);
    nextDiscovery = 2;
    if (operate(operation.data(), 1) != 1
        || published != (reachedHarrogath | customWaypoints | stonyField)) return 41;

    set(normal.data(), 2, reachedHarrogath);
    nextDiscovery = 0;
    if (operate(operation.data(), 1) != 1 || published != (reachedHarrogath | stonyField)) return 42;

    const auto customBefore = ledgerBytes(customLedger);
    if (customBefore.size() != 56 || !customBefore.starts_with("RKSWPC01")
        || ledgerBytes(vanillaLedger) != vanillaBefore
        || ledgerBytes(dedicatedLedger) != dedicatedBefore) return 44;

    set(normal.data(), 2, reachedHarrogath | customWaypoints);
    if (operate(operation.data(), 1) != 1
        || published != (reachedHarrogath | stonyField | customWaypoints)) return 45;

    set(normal.data(), 2, WaypointMask{1});
    set(compiled.definitions.data() + 39 * levelDefsRowSize, levelDefsQuestFlagEx, 26u);
    if (operate(operation.data(), 1) != 1 || published != 1
        || ledgerBytes(customLedger) != customBefore) return 46;

    compiled = CompiledTables();
    if (operate(operation.data(), 1) != 1 || published != (1 | coldPlains)) return 47;

    compiled = CompiledTables(true);
    profile = resolveSaveFolder(fixtureRoot, secondPackage);
    set(normal.data(), 2, WaypointMask{1});
    if (operate(operation.data(), 1) != 1 || published != 1
        || std::filesystem::exists(customLedger.filename())) return 48;

    profile = oldFixtureProfile;
    std::filesystem::remove_all(fixtureRoot);
#else
    set(game.data(), 0x101, offlineGameMode);
    constexpr auto reachedHarrogath = 1 | actTwoTown | (WaypointMask{1} << 18)
        | (WaypointMask{1} << 27) | (WaypointMask{1} << 30);
    constexpr auto secretCow = WaypointMask{1} << 39;
    constexpr auto labyrinth = WaypointMask{1} << 40;
    constexpr auto hallsOfPain = WaypointMask{1} << 35;
    constexpr auto iceCave = WaypointMask{1} << 34;
    constexpr auto frozenTundra = WaypointMask{1} << 36;
    constexpr auto guarded = secretCow | labyrinth | hallsOfPain | iceCave;
    set(normal.data(), 2, reachedHarrogath | guarded | frozenTundra);
    if (operate(operation.data(), 1) != 1
        || published != (reachedHarrogath | guarded | frozenTundra | coldPlains | laterAct)) return 25;

    set(normal.data(), 2, reachedHarrogath);
    if (operate(operation.data(), 1) != 1
        || published != (reachedHarrogath | frozenTundra | coldPlains | laterAct)) return 26;

    set(normal.data(), 2, reachedHarrogath | secretCow);
    if (operate(operation.data(), 1) != 1
        || published != (reachedHarrogath | secretCow | frozenTundra | coldPlains | laterAct)) return 27;

    set(normal.data(), 2, WaypointMask{1});
    auto* const actFour = compiled.menu.data() + 3 * actInfoRowSize;
    set(actFour, actInfoWaypoints + 3 * 4, -1);
    if (operate(operation.data(), 1) != 1 || published != 1) return 28;
    set(actFour, actInfoWaypoints + 3 * 4, 39);
    set(compiled.definitions.data() + 39 * levelDefsRowSize, levelDefsQuestFlagEx, 26u);
    if (operate(operation.data(), 1) != 1 || published != 1) return 29;
    set(compiled.definitions.data() + 39 * levelDefsRowSize, levelDefsQuestFlagEx, 40u);
    set(compiled.levels.data() + 115 * levelsRowSize, levelsWaypoint, std::uint8_t{255});
    if (operate(operation.data(), 1) != 1 || published != 1) return 30;
    set(compiled.levels.data() + 115 * levelsRowSize, levelsWaypoint, std::uint8_t{34});
    if (operate(operation.data(), 1) != 1 || published != (1 | coldPlains)) return 31;
#endif

#ifndef SHARED_WAYPOINTS_GENERAL
    const auto package = profile / L"MyReimagined.mpq";
    const auto expectedProfile = profile / L"mods" / L"MyReimagined";
    const auto otherProfile = profile / L"mods" / L"OtherSaves";
    for (const auto& path : {package, expectedProfile, otherProfile}) {
        if (!std::filesystem::create_directories(path)) return 32;
    }
    std::ofstream(package / L"modinfo.json") << R"({"savepath":"MyReimagined/"})";
    if (resolveModSaveFolder(profile, package) != std::filesystem::canonical(expectedProfile)) return 33;
    std::ofstream(package / L"modinfo.json") << R"({"savepath":"OtherSaves"})";
    if (!resolveModSaveFolder(profile, package).empty()) return 34;
    std::filesystem::remove(package / L"modinfo.json");
    if (!resolveModSaveFolder(profile, package).empty()) return 35;

    // Toolkit slot N saves into MyReimagined-sN (ADR 0004); look-alike folders stay refused.
    const auto slotProfile = profile / L"mods" / L"MyReimagined-s2";
    std::vector<std::filesystem::path> lookAlikes;
    for (const auto* name : {L"MyReimagined-s", L"MyReimagined-sx", L"MyReimagined-s2x", L"MyReimagined2"}) {
        lookAlikes.push_back(profile / L"mods" / name);
    }
    if (!std::filesystem::create_directories(slotProfile)) return 49;
    std::ofstream(package / L"modinfo.json") << R"({"savepath":"MyReimagined-s2/"})";
    if (resolveModSaveFolder(profile, package) != std::filesystem::canonical(slotProfile)) return 50;
    for (const auto& lookAlike : lookAlikes) {
        if (!std::filesystem::create_directories(lookAlike)) return 51;
        std::ofstream(package / L"modinfo.json") << R"({"savepath":")" << lookAlike.filename().string() << R"("})";
        if (!resolveModSaveFolder(profile, package).empty()) return 52;
        std::filesystem::remove(lookAlike);
    }
    std::filesystem::remove(package / L"modinfo.json");
    std::filesystem::remove(slotProfile);
    for (const auto& directory : {package, otherProfile, expectedProfile, profile / L"mods"}) {
        std::filesystem::remove(directory);
    }
#endif

    const auto config = profile / L"d2rloader.toml";
    std::ofstream(config) << "[d2rloader]\nlaunch_arguments = '-txt'\n";
    if (!permitsSaveArguments(L"D2RLoader.exe -mod BKVince") || !permitsConfiguredSaveArguments(config)) return 23;
    std::ofstream(config) << "[d2rloader]\nlaunch_arguments = '-txt -savepath elsewhere'\n";
    if (permitsConfiguredSaveArguments(config)) return 24;

    for (const auto& entry : std::filesystem::directory_iterator(profile)) {
        std::filesystem::remove(entry.path());
    }
    std::filesystem::remove(profile);
    VirtualFree(image, 0, MEM_RELEASE);
}
