// Loads the built DLL with a stand-in loader and I Hate TOMLs, and checks its settings file and page.
// `enabled = false`, so the plugin registers its page and touches nothing else.
#include "config_file.hpp"

#include <RuffnecKk/iht/i_hate_tomls_client.h>
#include <RuffnecKk/live_settings.hpp>

#include <iostream>

namespace {

namespace fs = std::filesystem;
namespace file = RuffnecKk::BulkSkill::ConfigFile;

PluginMenu::ClientInfo client{};
std::string schema, lastError;
unsigned checks{};

void Check(bool ok, const char* what) {
    ++checks;
    if (!ok) throw std::runtime_error(what);
}

std::uint64_t __cdecl Register(const D2RL::PluginContext*, const PluginMenu::ClientInfo* info) noexcept {
    client = *info;
    schema = info->schemaToml;
    return 1;
}
void __cdecl Unregister(std::uint64_t) noexcept { client = {}; }
void __cdecl Changed(std::uint64_t, const char*) noexcept {}
void __cdecl Open(std::uint64_t) noexcept {}
PluginMenu::Service menu{sizeof(menu), 1, Register, Unregister, Changed, Open, nullptr};

auto __cdecl Acquire(const D2RL::PluginContext*, const D2RL::PluginCommunication::AcquireServiceRequest*,
    D2RL::PluginCommunication::AcquiredService* out) noexcept -> D2RL::PluginCommunication::Result {
    out->table = &menu;
    out->handle = 1;
    out->tableSize = sizeof(menu);
    out->serviceVersion = 1;
    return D2RL::PluginCommunication::Result::Success;
}
auto __cdecl Release(const D2RL::PluginContext*, std::uint64_t) noexcept -> D2RL::PluginCommunication::Result {
    return D2RL::PluginCommunication::Result::Success;
}
D2RL::PluginCommunicationService communication{sizeof(communication), 1, nullptr, Acquire, Release, nullptr, nullptr, nullptr};

auto __cdecl Query(const D2RL::PluginContext*, D2RL::ServiceId id, std::uint32_t, const void** out) noexcept -> D2RL::ServiceQueryResult {
    *out = id == static_cast<D2RL::ServiceId>(21) ? &communication : nullptr;
    return *out != nullptr ? D2RL::ServiceQueryResult::Success : D2RL::ServiceQueryResult::Unavailable;
}
void __cdecl Quiet(const D2RL::PluginContext*, const char*) noexcept {}
void __cdecl KeepError(const D2RL::PluginContext*, const char* text) noexcept { lastError = text; }

auto Get(const std::string& key) -> std::string {
    char out[256]{};
    Check(client.get(key.c_str(), out, sizeof(out), client.user), "a setting could not be read");
    return out;
}
auto Set(const std::string& key, const std::string& value) -> bool {
    char error[256]{};
    return client.set(key.c_str(), value.c_str(), error, sizeof(error), client.user);
}

void Run(const wchar_t* dll) {
    const auto module = LoadLibraryW(dll);
    Check(module != nullptr, "the DLL does not map");
    const auto load = reinterpret_cast<bool(__cdecl*)(const D2RL::PluginContext*) noexcept>(GetProcAddress(module, "D2RLoaderLoadPlugin"));
    const auto unload = reinterpret_cast<void(__cdecl*)() noexcept>(GetProcAddress(module, "D2RLoaderUnloadPlugin"));
    const auto info = reinterpret_cast<const D2RL::PluginInfo*(__cdecl*)() noexcept>(GetProcAddress(module, "D2RLoaderGetPluginInfo"));
    Check(load != nullptr && unload != nullptr && info != nullptr, "an export is missing");
    Check(std::string_view(info()->id) == "ruffneckk-bulk-skill-point-allocation" && std::string_view(info()->version) == "2.0.0", "wrong identity");

    const auto game = fs::temp_directory_path() / ("bulk-skill-callbacks-" + std::to_string(GetCurrentProcessId()));
    const auto support = game / "mods/ModA/d2rloader", mod = support / "config", global = game / "d2rloader/config";
    const auto supportText = support.wstring(), gameText = game.wstring(), configText = (global / "ruffneckk-bulk-skill-point-allocation.toml").wstring();
    constexpr const wchar_t* Toml = L"BulkSkillPointAllocation.toml";
    constexpr const wchar_t* Json = L"BulkSkillPointAllocation.json";
    D2RL::PluginApi api{};
    api.apiSize = sizeof(api);
    api.queryService = Query;
    api.logInfo = Quiet;
    api.logWarn = Quiet;
    api.logError = KeepError;
    D2RL::PluginContext context{};
    context.contextSize = sizeof(context);
    context.abiVersion = D2RL_PLUGIN_ABI_VERSION;
    context.api = &api;
    context.loadScope = D2RL::LoadScope::Global;
    context.scopeRootDirectory = gameText.c_str();
    context.pluginConfigPath = configText.c_str();
    context.activeMod = "ModA";
    context.modSupportDirectory = supportText.c_str();

    // The oldest JSON settings carry over, into a TOML file beside them
    Check(file::Write(mod / Json, "{ // \"skillPointsPerCtrlClick\": 9,\n \"enabled\": false, \"skillPointsPerCtrlClick\": 17 }"), "test file");
    Check(load(&context) && client.get != nullptr, "the plugin did not load on JSON settings");
    Check(fs::exists(mod / Toml) && !fs::exists(global / Toml) && Get("skillPointsPerCtrlClick") == "17", "JSON settings were lost");
    unload();
    Check(client.get == nullptr, "the page stayed after unload");

    // The mod's file wins over the global one, and edits stay in it, comments and line ends included
    const std::string globalText = "enabled = false\nskillPointsPerCtrlClick = 3\n";
    Check(file::Write(global / Toml, globalText), "test file");
    Check(file::Write(mod / Toml, "# player\r\nenabled = false\r\nconfirmShiftAllocation = true\r\nskillPointsPerCtrlClick = 7 # keep\r\n"), "test file");
    Check(load(&context) && Get("skillPointsPerCtrlClick") == "7", "the mod's settings were not used");
    Check(Set("skillPointsPerCtrlClick", "8") && Get("skillPointsPerCtrlClick") == "8", "an edit was refused");
    Check(file::Read(mod / Toml) == "# player\r\nenabled = false\r\nconfirmShiftAllocation = true\r\nskillPointsPerCtrlClick = 8 # keep\r\n", "an edit changed more than its value");
    for (const char* bad : {"0", "1001", "text", "3\nenabled = true", "3 # note"}) {
        Check(!Set("skillPointsPerCtrlClick", bad) && Get("skillPointsPerCtrlClick") == "8", "a bad value was accepted");
    }
    Check(!Set("refund.single_removal", "\"Ctrl+RightClick\"") && !Set("other", "1"), "a clash or an unknown setting was accepted");
    unsigned fields{};
    for (std::size_t at = 0; (at = schema.find("key = \"", at)) != schema.npos; ++fields) {
        at += 7;
        const auto key = schema.substr(at, schema.find('"', at) - at);
        const auto value = Get(key);
        Check(Set(key, value) && Get(key) == value, "a setting refuses its own value");
    }
    Check(fields == 8, "the page lost a setting");
    Check(Set("enabled", "true") && Get("enabled") == "true", "the switch for the next start was not saved");
    Check(file::Read(global / Toml) == globalText, "an edit reached the global file");
    unload();

    // Without a mod file the global one counts; a bad file stops the load and is named; no file gives the defaults
    fs::remove_all(mod);
    Check(load(&context) && Get("skillPointsPerCtrlClick") == "3", "the global settings were not used");
    unload();
    Check(file::Write(global / Toml, "enabled = maybe\n") && !load(&context), "a bad file was accepted");
    Check(lastError.find("BulkSkillPointAllocation.toml") != lastError.npos, "the bad file is not named");
    Check(file::Read(global / Toml) == "enabled = maybe\n", "a bad file was changed");

    fs::remove_all(game);
    FreeLibrary(module);
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        Check(argc == 2, "expected the DLL path");
        Run(argv[1]);
        std::cout << checks << " settings checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
