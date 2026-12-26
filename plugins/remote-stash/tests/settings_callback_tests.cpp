#include <windows.h>
#include <RuffnecKk/iht/i_hate_tomls_client.h>
#include <RuffnecKk/live_settings.hpp>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {
unsigned checks{}, notifications{}, registrations{}, releases{};
bool available = true, saveAllowed = true, deferred{};
PluginMenu::ClientInfo client{};
std::string schema, document;
D2RL::Lifecycle::DataTablesLoadedListener afterLoad{};
void Check(bool ok, const char* what) { ++checks; if (!ok) throw std::runtime_error(what); }
std::uint64_t __cdecl Register(const D2RL::PluginContext*, const PluginMenu::ClientInfo* info) noexcept {
    client = *info; schema = info->schemaToml; ++registrations; return 1;
}
void __cdecl Unregister(std::uint64_t) noexcept { client = {}; }
void __cdecl Changed(std::uint64_t, const char*) noexcept { ++notifications; }
void __cdecl Open(std::uint64_t) noexcept {}
PluginMenu::Service menu{sizeof(menu), 1, Register, Unregister, Changed, Open, nullptr};
auto __cdecl Acquire(const D2RL::PluginContext*, const D2RL::PluginCommunication::AcquireServiceRequest*,
        D2RL::PluginCommunication::AcquiredService* out) noexcept -> D2RL::PluginCommunication::Result {
    if (!available || deferred) return D2RL::PluginCommunication::Result::NotFound;
    out->table = &menu; out->handle = 1; out->tableSize = sizeof(menu); out->serviceVersion = 1;
    return D2RL::PluginCommunication::Result::Success;
}
auto __cdecl Release(const D2RL::PluginContext*, std::uint64_t) noexcept -> D2RL::PluginCommunication::Result {
    ++releases; return D2RL::PluginCommunication::Result::Success;
}
D2RL::PluginCommunicationService communication{sizeof(communication), 1, nullptr, Acquire, Release, nullptr, nullptr, nullptr};
auto __cdecl Listen(const D2RL::PluginContext*, const D2RL::Lifecycle::DataTablesLoadedListener* info,
        std::uint64_t* handle) noexcept -> D2RL::Lifecycle::Result { afterLoad = *info; *handle = 1; return D2RL::Lifecycle::Result::Success; }
auto __cdecl Remove(const D2RL::PluginContext*, std::uint64_t) noexcept -> D2RL::Lifecycle::Result { return D2RL::Lifecycle::Result::Success; }
const D2RL::LifecycleService lifecycle = [] {
    D2RL::LifecycleService service{};
    service.serviceSize = sizeof(service); service.serviceVersion = D2RL::LifecycleService::AbiVersion;
    service.registerDataTablesLoadedListener = Listen; service.unregisterDataTablesLoadedListener = Remove;
    return service;
}();
auto __cdecl Query(const D2RL::PluginContext*, D2RL::ServiceId id, std::uint32_t, const void** out) noexcept -> D2RL::ServiceQueryResult {
    *out = id == static_cast<D2RL::ServiceId>(21) && available ? &communication
        : id == D2RL::ServiceId::Lifecycle ? static_cast<const void*>(&lifecycle) : nullptr;
    return *out ? D2RL::ServiceQueryResult::Success : D2RL::ServiceQueryResult::Unavailable;
}
bool __cdecl Read(const D2RL::PluginContext*, char* out, std::uint32_t size, std::uint32_t* required) noexcept {
    if (required) *required = static_cast<std::uint32_t>(document.size()+1);
    if (document.size() >= size) return false;
    std::memcpy(out, document.c_str(), document.size()+1); return true;
}
bool __cdecl Write(const D2RL::PluginContext*, const char* text) noexcept { if (!saveAllowed) return false; document = text; return true; }
std::string Get(const char* key) { char out[4096]{}; Check(client.get && client.get(key,out,sizeof(out),client.user), "production getter failed"); return out; }
bool Set(std::string_view key,const char* value) { const std::string name(key); char error[512]{}; const bool ok = client.set && client.set(name.c_str(),value,error,sizeof(error),client.user); if(!ok) std::cerr << "Rejected " << name << ": " << error << "\n"; return ok; }
// The DLL runs with enabled = false, so it registers its settings page and touches nothing else.
void Run(const wchar_t* dllPath) {
    const auto module = LoadLibraryW(dllPath); Check(module != nullptr, "cannot map candidate DLL");
    using LoadFn = bool(__cdecl*)(const D2RL::PluginContext*) noexcept;
    using UnloadFn = void(__cdecl*)() noexcept;
    const auto load = reinterpret_cast<LoadFn>(GetProcAddress(module,"D2RLoaderLoadPlugin"));
    const auto unload = reinterpret_cast<UnloadFn>(GetProcAddress(module,"D2RLoaderUnloadPlugin"));
    Check(load && unload, "candidate exports missing");
    document = "# player\r\nenabled = false\r\nhotkey_enabled = false\r\nhotkey = \"SHIFT+R\"\r\n[button]\r\nwidth = 128 # keep\r\n";
    D2RL::PluginApi api{}; api.apiSize = sizeof(api); api.queryService = Query; api.readConfig = Read; api.writeConfig = Write;
    D2RL::PluginContext context{}; context.contextSize = sizeof(context); context.abiVersion = 5; context.api = &api;
    context.exeBase = 1; context.loadScope = D2RL::LoadScope::Global; context.pluginConfigPath = L"ruffneckk-remote-stash.toml";
    context.buildName = "fixture"; context.loaderVersionNumber = 0x010401;
    Check(!load(&context), "a loader older than 1.4.2 was accepted"); context.loaderVersionNumber = 0x010402;
    available = false; Check(load(&context), "missing hub prevented disabled plugin loading"); unload();
    available = true; deferred = true; Check(load(&context), "late hub prevented plugin loading");
    Check(!client.set && afterLoad.callback, "late provider not deferred"); deferred = false;
    afterLoad.callback(&context,nullptr,afterLoad.userData); Check(client.set && client.get, "deferred page not registered");
    for (const auto* key : {"button.sprite_file", "button.lowend_sprite_file", "button.normal_frame", "button.pressed_frame", "button.disabled_frame", "button.hovered_frame"})
        Check(schema.find(std::string("key = \"")+key+"\"\nrestart = true")!=schema.npos,"cached sprite preference lacks restart flag");
    Check(schema.find("geometry updates when Inventory opens")!=schema.npos,"geometry lifecycle notice missing");
    const auto countBefore = notifications;
    Check(Set("button.width","160"),"live scalar edit refused"); Check(Get("button.width")=="160","running getter did not change");
    Check(document.find("# player\r\n") == 0 && document.find(" # keep\r\n") != document.npos,"comments or CRLF lost");
    document = RuffnecKk::LiveSettings::Edit(document,"button.height","112");
    Check(Set("diagnostics.enabled","true"),"diagnostics edit refused");
    Check(Get("button.height")=="80","unrelated manual edit was silently applied");
    Check(document.find("height = 112")!=document.npos,"unrelated saved edit was lost");
    for (const auto* bad : {"0","999999999999","oops","3\nenabled=true","3 # injected"}) {
        Check(!Set("button.width",bad),"invalid edit accepted"); Check(Get("button.width")=="160","invalid edit changed running settings");
    }
    saveAllowed = false; Check(!Set("button.width","192"),"failed SDK save accepted"); Check(Get("button.width")=="160","failed SDK save changed state"); saveAllowed=true;
    Check(Set("hotkey","\"CTRL+F4\""),"hotkey edit rejected"); Check(Get("hotkey")=="\"CTRL+F4\"","hotkey getter stale");
    for (unsigned i=0;i<50;++i) Check(Set("diagnostics.enabled","false"),"repeated edit failed");
    unsigned fields{};
    for(std::size_t at=0;(at=schema.find("key = \"",at))!=schema.npos;) {
        at+=7; const auto end=schema.find('"',at); Check(end!=schema.npos,"malformed schema key");
        const auto key=schema.substr(at,end-at); const auto value=Get(key.c_str());
        Check(Set(key,value.c_str()),"schema field rejected its own running value");
        Check(Get(key.c_str())==value,"schema round-trip changed value"); ++fields; at=end+1;
    }
    Check(fields==20U,"settings schema lost a field");
    Check(Set("enabled","true"),"master preference refused"); Check(Get("enabled")=="true","saved master preference stale");
    Check(notifications==countBefore,"hub-originated setter requested redundant refresh");
    unload(); Check(!client.set,"page not unregistered on unload"); FreeLibrary(module);
}
}
int wmain(int argc,wchar_t** argv) {
    try { Check(argc==2,"expected the DLL path"); Run(argv[1]);
        Check(registrations==1 && releases>=1,"provider lease lifecycle mismatch");
        std::cout << checks << " production settings callback checks passed\n"; return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
