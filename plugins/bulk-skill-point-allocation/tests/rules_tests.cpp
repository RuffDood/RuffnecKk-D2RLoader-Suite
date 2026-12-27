// Host tests of the settings, the page and the refund rules. argv: the shipped TOML, 1.5.0's shipped TOML.
#include "config_file.hpp"
#include "rules.hpp"
#include "settings_page.hpp"

#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

using namespace RuffnecKk::BulkSkill;

#define CHECK(condition) do { if (!(condition)) { std::cerr << "Failed at line " << __LINE__ << ": " #condition "\n"; return 1; } } while (false)

template<class Fn> auto Refuses(Fn fn) -> bool {
    try { fn(); } catch (const std::exception&) { return true; }
    return false;
}

auto Read(const char* path) -> std::string {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error(std::string("cannot open ") + path);
    return {std::istreambuf_iterator<char>(file), {}};
}

int main(int argc, char** argv) try {
    CHECK(argc == 3);
    // Settings
    const auto shipped = Read(argv[1]);
    CHECK(Parse(shipped) == Settings{});
    CHECK(Parse(Read(argv[2])) == Settings{});
    CHECK(Parse("") == Settings{});
    const auto custom = Parse("enabled = false\nskillPointsPerCtrlClick = 1000\nconfirmShiftAllocation = true\n[d2rl]\nx = 1\n[refund]\n"
        "enabled = false\nsingle_removal = 'Alt+MiddleClick'\nbatch_removal = 'Mouse4'\nall_removal = 'Shift+Mouse5'\nbatch_points = 12\n");
    CHECK(!custom.enabled && !custom.refundEnabled && custom.pointsPerCtrlClick == 1000 && custom.batchPoints == 12);
    CHECK(Match(custom, 3, 4) == Action::Single && Match(custom, 4, 0) == Action::Batch && Match(custom, 5, 2) == Action::All);
    for (const char* bad : {"skillPointsPerCtrlClick = 0", "skillPointsPerCtrlClick = 1001", "skillPointsPerCtrlClick = 5.0", "enabled = 'true'",
             "unknown = 1", "refund = false", "[refund]\nbatch_points = '5'", "[refund]\nsingle_removal = 'LeftClick'", "[refund]\nsingle_removal = 4",
             "[refund]\nsingle_removal = 'Ctrl+Shift+RightClick'", "[refund]\nsingle_removal = 'Ctrl+RightClick'", "[refund]\nother = 1", "enabled = "}) {
        CHECK(Refuses([&] { (void)Parse(bad); }));
    }
    const Settings standard;
    CHECK(Match(standard, 2, 0) == Action::Single && Match(standard, 2, 1) == Action::Batch && Match(standard, 2, 2) == Action::All);
    CHECK(!Match(standard, 2, 3) && !Match(standard, 2, 4) && !Match(standard, 1, 0) && !Match(standard, 3, 0));
    const auto old = ParseOldJson(R"({ "enabled": true, "skillPointsPerCtrlClick" : 17, "confirmShiftAllocation": true })");
    CHECK(old.enabled && old.pointsPerCtrlClick == 17 && !old.diagnostics);
    CHECK(!ParseOldJson(R"({"enabled":false})").enabled && ParseOldJson("{}") == Settings{});
    CHECK(ParseOldJson("{ // \"enabled\": false,\n /* \"skillPointsPerCtrlClick\": 9, */ \"note\": \"a // b\", \"skillPointsPerCtrlClick\": 3 }").pointsPerCtrlClick == 3);
    CHECK(ParseOldJson("{ // \"enabled\": false\n \"enabled\": true }").enabled);
    CHECK(Refuses([] { (void)ParseOldJson(R"({"skillPointsPerCtrlClick":5000})"); }) && Refuses([] { (void)ParseOldJson(R"({"enabled":"no"})"); }));

    // The settings file: 1.x's folders in 1.x's order, for a plugin in the global folder and in the mod's
    namespace fs = std::filesystem;
    const auto game = fs::temp_directory_path() / ("bulk-skill-tests-" + std::to_string(GetCurrentProcessId()));
    const auto support = game / "mods/ModA/d2rloader", modConfig = support / "config", globalConfig = game / "d2rloader/config";
    const auto supportText = support.wstring(), gameText = game.wstring(), modRoot = (game / "mods/ModA").wstring();
    const auto globalPath = (globalConfig / "id.toml").wstring(), modPath = (modConfig / "id.toml").wstring();
    D2RL::PluginContext context{};
    context.activeMod = "ModA";
    context.modSupportDirectory = supportText.c_str();
    context.loadScope = D2RL::LoadScope::Global;
    context.scopeRootDirectory = gameText.c_str();
    context.pluginConfigPath = globalPath.c_str();
    const auto places = [](const ConfigFile::Folders& folders, std::vector<fs::path> expected) {
        for (auto& path : expected) path = path.lexically_normal();
        return folders.all == expected;
    };
    CHECK(places(ConfigFile::Find(context), {modConfig, globalConfig}) && ConfigFile::Find(context).own == globalConfig);
    context.loadScope = D2RL::LoadScope::Mod;
    context.scopeRootDirectory = modRoot.c_str();
    context.pluginConfigPath = modPath.c_str();
    const auto folders = ConfigFile::Find(context);
    CHECK(places(folders, {modConfig, globalConfig}) && folders.own == modConfig);
    context.activeMod = nullptr;
    context.modSupportDirectory = nullptr;
    context.loadScope = D2RL::LoadScope::Global;
    context.scopeRootDirectory = gameText.c_str();
    context.pluginConfigPath = globalPath.c_str();
    CHECK(places(ConfigFile::Find(context), {globalConfig}));
    CHECK(ConfigFile::First(folders, L"x.toml").empty());
    CHECK(ConfigFile::Write(globalConfig / "x.toml", "global") && ConfigFile::First(folders, L"x.toml") == (globalConfig / "x.toml").lexically_normal());
    CHECK(ConfigFile::Write(modConfig / "x.toml", "old") && ConfigFile::Write(modConfig / "x.toml", "mod"));
    CHECK(ConfigFile::Read(ConfigFile::First(folders, L"x.toml")) == "mod" && !fs::exists(modConfig / "x.toml.new"));
    CHECK(ConfigFile::Write(modConfig / "x.toml", std::string(65537, ' ')) && Refuses([&] { (void)ConfigFile::Read(modConfig / "x.toml"); }));
    {
        const auto locked = CreateFileW((globalConfig / "x.toml").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(locked != INVALID_HANDLE_VALUE && Refuses([&] { (void)ConfigFile::Read(globalConfig / "x.toml"); }));
        CloseHandle(locked);
    }
    fs::remove_all(game);

    // Settings page: every key it shows reads, and an edit of the shipped file parses back
    int keys = 0;
    const auto schema = toml::parse(Page::Schema);
    for (const auto& setting : *schema["setting"].as_array()) {
        const auto key = *setting.at_path("key").value<std::string>();
        CHECK(Page::Value(custom, key));
        CHECK(Parse(RuffnecKk::LiveSettings::Edit(shipped, key, *Page::Value(custom, key))) != Settings{} || key == "diagnostics");
        ++keys;
    }
    CHECK(keys == 8 && !Page::Value(custom, "other"));

    // The Ctrl + click command
    const std::uint8_t plain[]{0x3B, 0x34, 0x12, 0, 0};
    const std::uint8_t shift[]{0x3B, 0x34, 0x12, 0xFF, 0xFF};
    CHECK((CtrlCommand(plain, 5, 5) == Command{0x3B, 0x34, 0x12, 4, 0}));
    CHECK((CtrlCommand(shift, 5, 1000) == Command{0x3B, 0x34, 0x12, 0xE7, 0x03}));
    CHECK((CtrlCommand(plain, 5, 1) == Command{0x3B, 0x34, 0x12, 0, 0}));
    CHECK(!CtrlCommand(plain, 4, 5) && !CtrlCommand(nullptr, 5, 5) && !CtrlCommand(plain + 1, 5 - 1, 5));

    // The icon's name and the refund message
    CHECK((ParseIcon("Tab0/SkillButtonContainer/SkillButton3 1,0") == Position{3, 2, 1}));
    CHECK((ParseIcon("SkillButton1 0,5") == Position{1, 1, 6}));
    for (const char* other : {"", "Tab0", "Cancel", "SkillButton", "SkillButton3", "SkillButton3 1", "SkillButton3 1,", "SkillButton3 1,0x", "SkillButton 1,0",
             "SkillButton3,1,0", "SkillButton300 1,0", "SkillButton1 255,0", "SkillButton3 1,0/Icon", "TextTab0"}) CHECK(!ParseIcon(other));
    for (const auto action : {Action::Single, Action::Batch, Action::All}) {
        const auto bytes = Encode({{3, 2, 1}, action});
        CHECK((Decode(bytes.data(), bytes.size()) == RefundRequest{{3, 2, 1}, action}));
    }
    const std::uint8_t wrong[]{1, 1, 1, 3};
    CHECK(!Decode(wrong, 4) && !Decode(wrong, 3) && !Decode(nullptr, 4));

    // How many ranks a refund takes
    std::vector<Learned> tree{{1, 8}, {3, 2}};
    CHECK(RanksToRemove(tree, 1, Action::Single, 5) == 1 && RanksToRemove(tree, 1, Action::Batch, 5) == 5 && RanksToRemove(tree, 1, Action::All, 5) == 8);
    CHECK(RanksToRemove(tree, 3, Action::Batch, 5) == 2 && RanksToRemove(tree, 9, Action::All, 5) == 0);
    for (int parent = 0; parent <= 20; ++parent) {
        for (int child = 0; child <= 2; ++child) {
            const Learned pair[]{{1, parent}, {2, child, {-1, 1, -1}}};
            for (const auto action : {Action::Single, Action::Batch, Action::All}) {
                const auto removed = RanksToRemove(pair, 1, action, 5);
                const auto spare = std::max(0, parent - (child > 0 ? 1 : 0));
                CHECK(removed == std::min(spare, action == Action::Single ? 1 : action == Action::Batch ? 5 : spare));
            }
        }
    }
    std::cout << "settings, page, command, message and refund rules passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
