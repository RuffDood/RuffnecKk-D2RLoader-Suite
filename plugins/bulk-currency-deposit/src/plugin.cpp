// Automatic Materials Deposit 2: one press puts materials and gold in the stash, through PluginSDK 0.6.0 services only.
#include "bulk_currency_deposit_policy.hpp"
#include "deposit.hpp"
#include "resource_ids.h"
#include "settings_page.hpp"

#include <D2RLPlugin/api.h>
#include <RuffnecKk/iht/i_hate_tomls_client.h>
#include <RuffnecKk/live_settings.hpp>

#include <Windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

using namespace ruffneckk::bulk_currency_deposit;
namespace in = D2RL::Input;
namespace net = D2RL::Network;
namespace ui = D2RL::Panels;

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "bulk-currency-deposit",
    .name = "Automatic Materials Deposit",
    .version = "2.0.0",
    .author = "RuffnecKk",
    .description = "Deposits supported materials and gold into the stash in one action.",
    .flags = D2RL::PluginFlags::Client,
};

constexpr std::uint32_t MinimumLoader = 0x010402;  // D2RLoader 1.4.2
constexpr std::uint32_t MaximumConfigBytes = 65536;

constexpr wchar_t OldConfigName[] = L"ruffneckk-bulk-currency-deposit.toml";  // up to 1.3.0
constexpr char LayoutPath[] = "data/global/ui/layouts/bulk-currency-deposit/inventory-button.json";
constexpr char MoldPath[] = "data/hd/global/ui/d2rloader/bulk-currency-deposit/button-mold.sprite";
constexpr char MoldLowendPath[] = "data/hd/global/ui/d2rloader/bulk-currency-deposit/button-mold.lowend.sprite";
constexpr char ButtonPath[] = "data/hd/global/ui/d2rloader/bulk-currency-deposit/deposit-button.sprite";
constexpr char ButtonLowendPath[] = "data/hd/global/ui/d2rloader/bulk-currency-deposit/deposit-button.lowend.sprite";

const D2RL::PluginContext* Context{};
Services Game;
const D2RL::InputService* Input{};
const D2RL::ResourceService* Resources{};
const D2RL::SharedEventService* Events{};

RuffnecKk::LiveSettings::Snapshot<Config> Running;
Config Boot;
StashLinks Links;
PluginMenu::Connection SettingsMenu;
std::atomic<std::uint32_t> Deposits{};

enum class Level : std::uint8_t { Info, Error };

void Log(Level level, const char* format, ...) noexcept {
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (level == Level::Info) Context->LogInfo(line);
    else Context->LogError(line);
}

// ---- Deposit ---------------------------------------------------------------------------------------------------------

auto Deposit() noexcept -> bool {
    const auto settings = Running.Read();
    if (const char* reason = Refusal(Game); reason != nullptr) {
        Log(Level::Info, "AutomaticMaterialsDeposit: nothing sent: %s.", reason);
        return false;
    }
    const auto result = Run(Game, *settings, Links);
    if (result.problem != nullptr) Log(Level::Error, "AutomaticMaterialsDeposit: %s.", result.problem);
    ++Deposits;
    Log(Level::Info, "AutomaticMaterialsDeposit: sent %u of %u materials and %d of %d gold (personal %d, %u shared tabs).",
        result.itemsSent, result.itemsFound, result.goldSent, result.goldFound, result.goldPersonal, result.tabsUsed);
    return true;
}

// The shortcut stays silent while the stash is closed: Shift+D then belongs to the game.
auto __cdecl OnShortcut(const D2RL::PluginContext*, const in::ActionEvent* event, void*) noexcept -> in::ActionResult {
    if (!StashOpen(Game)) return in::ActionResult::Ignored;
    if (event->kind == in::ActionEventKind::Pressed) (void)Deposit();
    return in::ActionResult::Handled;
}

auto __cdecl OnUiMessage(const D2RL::PluginContext*, const D2RL::SharedEvents::UiMessageEvent* event, void*) noexcept
    -> D2RL::SharedEvents::UiMessageAction {
    using Action = D2RL::SharedEvents::UiMessageAction;
    if (event->target == nullptr || event->command == nullptr || event->text == nullptr
        || !IsDepositUiMessage(event->target, event->command, event->text)) {
        return Action::Continue;
    }
    (void)Deposit();
    return Action::Consume;
}

void __cdecl OnStashLink(const D2RL::PluginContext*, const net::ServerCommandEvent* event, void*) noexcept {
    Links.Add(event->bytes, event->size);
}

// Unit IDs start over in the next game
void __cdecl OnGameLeft(const D2RL::PluginContext*, const D2RL::Lifecycle::GameplayEvent*, void*) noexcept {
    Links.Clear();
}

// ---- Settings page of I Hate TOMLs (optional) --------------------------------------------------------------------------

auto Document() -> std::string {
    std::vector<char> bytes(MaximumConfigBytes);
    std::uint32_t required{};
    if (!Context->ReadConfig(bytes.data(), MaximumConfigBytes, &required)) {
        throw std::runtime_error("Cannot read the current configuration.");
    }
    return bytes.data();
}

bool __cdecl GetSetting(const char* key, char* out, std::uint32_t size, void*) noexcept {
    try {
        if (key == nullptr || out == nullptr || !LivePage::Known(key)) return false;
        const auto value = LivePage::Value(LivePage::IsLive(key) ? *Running.Read() : LivePage::Parse(Document()), key);
        if (value.size() >= size) return false;
        std::memcpy(out, value.c_str(), value.size() + 1);
        return true;
    } catch (...) {
        return false;
    }
}

bool __cdecl SetSetting(const char* key, const char* value, char* error, std::uint32_t errorSize, void*) noexcept {
    try {
        if (key == nullptr || value == nullptr || !LivePage::Known(key)) throw std::invalid_argument("Unknown setting.");
        const auto document = Document();
        (void)LivePage::Parse(document);
        const auto edited = LivePage::Edit(document, key, LivePage::FileValue(key, value));
        const auto next = std::make_shared<const Config>(LivePage::CopyLive(*Running.Read(), LivePage::Parse(edited), key));
        if (!Context->WriteConfig(edited.c_str())) throw std::runtime_error("Cannot save; the running settings were kept.");
        Running.Publish(next);
        return true;
    } catch (const std::exception& reason) {
        if (error != nullptr && errorSize != 0) std::snprintf(error, errorSize, "%s", reason.what());
    } catch (...) {
        if (error != nullptr && errorSize != 0) std::snprintf(error, errorSize, "The setting could not be changed.");
    }
    return false;
}

// ---- Load --------------------------------------------------------------------------------------------------------------

template<class Service>
auto Query(const Service*& service, std::uint32_t needed) noexcept -> bool {
    if (Context->QueryService(&service) == D2RL::ServiceQueryResult::Success && service->serviceSize >= needed) return true;
    service = nullptr;
    return false;
}

auto Embedded(std::uint16_t id) noexcept -> std::span<const std::uint8_t> {
    const auto module = reinterpret_cast<HMODULE>(&__ImageBase);
    const auto entry = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    const auto loaded = entry != nullptr ? LoadResource(module, entry) : nullptr;
    const auto* bytes = loaded != nullptr ? static_cast<const std::uint8_t*>(LockResource(loaded)) : nullptr;
    return bytes != nullptr ? std::span{bytes, SizeofResource(module, entry)} : std::span<const std::uint8_t>{};
}

auto Register(const char* path, const void* bytes, std::size_t size) noexcept -> bool {
    const D2RL::Resources::ResourceRegistration resource{
        .structSize = D2RL::Resources::ResourceRegistrationSize, .path = path, .bytes = bytes, .byteCount = size};
    D2RL::Resources::RegistrationHandle handle = D2RL::Resources::InvalidHandle;
    return size != 0 && Resources->registerResource(Context, &resource, &handle) == D2RL::Resources::Result::Success;
}

// The click message and the art are always there: a mod can place its own button, for example in the stash panel.
auto StartButton() -> const char* {
    if (!Query(Resources, D2RL::ResourceServiceRequiredSize) || Context->QueryService(&Events) != D2RL::ServiceQueryResult::Success) {
        return "a resource or event service is missing";
    }
    constexpr struct {
        const char* path;
        std::uint16_t id;
    } Art[]{{MoldPath, BULK_CURRENCY_DEPOSIT_BUTTON_MOLD_RESOURCE_ID}, {MoldLowendPath, BULK_CURRENCY_DEPOSIT_BUTTON_MOLD_LOWEND_RESOURCE_ID},
        {ButtonPath, BULK_CURRENCY_DEPOSIT_BUTTON_RESOURCE_ID}, {ButtonLowendPath, BULK_CURRENCY_DEPOSIT_BUTTON_LOWEND_RESOURCE_ID}};
    for (const auto& art : Art) {
        const auto bytes = Embedded(art.id);
        if (!Register(art.path, bytes.data(), bytes.size())) return "a button image was refused";
    }
    const D2RL::SharedEvents::UiMessageListener click{
        .structSize = D2RL::SharedEvents::UiMessageListenerSize, .priority = 1000, .callback = OnUiMessage};
    D2RL::SharedEvents::ListenerHandle listener{};
    if (Events->registerUiMessageListener(Context, &click, &listener) != D2RL::SharedEvents::Result::Success) {
        return "the button's click listener was refused";
    }
    if (!Boot.inventoryButtonEnabled) return nullptr;
    const auto layout = BuildButtonLayoutJson(Boot.button);
    if (!Register(LayoutPath, layout.data(), layout.size())) return "the button layout was refused";
    // Mouse only: a new focus stop in the controller Inventory could break its D-pad path
    const ui::ChildLayoutRegistration child{
        .structSize = ui::ChildLayoutRegistrationSize,
        .flags = ui::ChildLayoutFlags::KeyboardMouseOnly,
        .stockPanel = ui::StockPanel::PlayerInventory,
        .localId = "inventory-button",
    };
    ui::ChildLayoutHandle handle{};
    return Game.panels->registerChildLayout(Context, &child, &handle) == ui::Result::Success ? nullptr : "the button layout was refused";
}

auto StartShortcut() noexcept -> const char* {
    if (!Query(Input, D2RL::InputServiceRequiredSize)) return "the input service is missing";
    const in::ActionRegistration action{
        .structSize = in::ActionRegistrationSize,
        .logicalId = "bulk-currency-deposit",  // the player's own key binding is stored under this name
        .displayName = "Automatic Materials Deposit",
        .category = "RuffnecKk Suite",
        .defaultPrimary = {in::Key::D, in::Modifier::Shift},
        .callback = OnShortcut,
        .context = in::ActionContext::World,
    };
    in::ActionHandle handle{};
    return Input->registerAction(Context, &action, &handle) == in::Result::Success ? nullptr : "the shortcut was refused";
}

auto StartLinks() noexcept -> const char* {
    namespace life = D2RL::Lifecycle;
    const D2RL::LifecycleService* lifecycle{};
    const life::GameplayEventListener listener{
        .structSize = life::GameplayEventListenerSize, .kind = life::GameplayEventKind::GameLeft, .callback = OnGameLeft};
    life::ListenerHandle listening{};
    if (!Query(lifecycle, D2RL::LifecycleServiceRequiredSize)
        || lifecycle->registerGameplayEventListener(Context, &listener, &listening) != life::Result::Success) {
        return "the game listener was refused";
    }
    const net::ServerCommandObserverRegistration links{
        .structSize = net::ServerCommandObserverRegistrationSize,
        .opcodes = D2RL::ServerCommands::MakeOpcodeMask(D2RL::ServerCommands::UnitLinkSharedStashOpcode),
        .callback = OnStashLink,
    };
    net::ServerCommandObserverHandle handle{};
    return Game.network->observeServerCommands(Context, &links, &handle) == net::Result::Success ? nullptr
                                                                                                 : "the stash link observer was refused";
}

auto Report(const char* feature, const char* reason) noexcept -> bool {
    if (reason == nullptr) Log(Level::Info, "AutomaticMaterialsDeposit: %s on.", feature);
    else Log(Level::Error, "AutomaticMaterialsDeposit: %s off: %s.", feature, reason);
    return reason == nullptr;
}

auto __cdecl Status(D2R::Game::Client*, const D2RL::ConsoleCommandContext* command, void*) noexcept -> D2RL::ConsoleCommandResult {
    const auto settings = Running.Read();
    char line[256];
    std::snprintf(line, sizeof(line), "Automatic Materials Deposit 2.0.0: gold=%s cube=%s include=%zu exclude=%zu button=%s stashUnits=%zu deposits=%u",
        settings->depositGold ? "on" : "off", settings->includeCubeMaterials ? "on" : "off", settings->includeItemCodes.size(),
        settings->excludeItemCodes.size(), Boot.inventoryButtonEnabled ? "injected" : "external", Links.Size(), Deposits.load());
    command->plugin->WriteConsoleMessage(line);
    Log(Level::Info, "%s", line);
    return D2RL::ConsoleCommandResult::Handled;
}

// The loader names a configuration after the plugin ID; versions up to 1.3.0 read their own file name. Its settings move over
// once, and the old file stays beside it as a backup. Renaming comes first: a file that cannot be renamed would come
// back at every start and undo later edits.
void TakeOverOldConfig() {
    if (Context->pluginConfigPath == nullptr) return;
    const auto old = std::filesystem::path(Context->pluginConfigPath).parent_path() / OldConfigName;
    std::error_code error;
    if (!std::filesystem::is_regular_file(old, error)) return;
    auto backup = old;
    backup += L".old";
    if (std::filesystem::exists(backup, error)) return;  // done before: 1.3.0 ran again since and wrote a new file
    std::string text;
    {
        std::ifstream input(old, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(input), {});
    }
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
    try {
        (void)LivePage::Parse(text);
    } catch (const std::exception& reason) {
        Log(Level::Error, "AutomaticMaterialsDeposit: the old configuration is not used (%s).", reason.what());
        return;
    }
    std::filesystem::rename(old, backup, error);
    if (error) {
        Log(Level::Error, "AutomaticMaterialsDeposit: the old configuration is not used: it cannot be renamed.");
        return;
    }
    if (Context->WriteConfig(text.c_str())) {
        Log(Level::Info, "AutomaticMaterialsDeposit: took over the settings of the old configuration, now kept as a .old file.");
        return;
    }
    std::filesystem::rename(backup, old, error);
    Log(Level::Error, "AutomaticMaterialsDeposit: the old configuration could not be saved under its new name.");
}

auto Load() -> bool {
    if (Context->loaderVersionNumber < MinimumLoader) {
        Log(Level::Error, "AutomaticMaterialsDeposit: D2RLoader 1.4.2 or later is required.");
        return false;
    }
    const char* build = D2RL::GetBuildName(Context);
    Log(Level::Info, "AutomaticMaterialsDeposit: 2.0.0 on D2R build %s.", build != nullptr ? build : "unknown");
    TakeOverOldConfig();
    Boot = LivePage::Parse(Document());
    Running.Set(Boot);
    (void)SettingsMenu.Start(Context, LivePage::Schema, GetSetting, SetSetting, nullptr);
    if (!Boot.enabled) {
        Log(Level::Info, "AutomaticMaterialsDeposit: disabled in its TOML.");
        return true;
    }
    Game.context = Context;
    if (!Query(Game.panels, D2RL::PanelServiceCloseStockPanelFieldEnd) || !Query(Game.network, D2RL::NetworkServiceSendClientCommandFieldEnd)
        || !Query(Game.inventory, D2RL::InventoryServiceAdvancedStashFieldEnd) || !Query(Game.units, D2RL::UnitServiceHandleFromIdentityFieldEnd)
        || !Query(Game.stats, D2RL::StatServiceReadStatFieldEnd) || !Query(Game.widgets, D2RL::WidgetServiceGetWidgetStateFieldEnd)) {
        Log(Level::Error, "AutomaticMaterialsDeposit: a D2RLoader service is missing.");
        return false;
    }
    if (!Report("stash lookup", StartLinks())) return false;  // without it nothing can be sent
    (void)Report("button", StartButton());
    (void)Report("shortcut", StartShortcut());
    (void)Context->RegisterConsoleCommand("bulk-currency-deposit", Status, "Automatic Materials Deposit status");
    return true;
}

} // namespace

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
    return &Info;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
    if (context == nullptr) return false;
    Context = context;
    try {
        if (Load()) return true;
    } catch (const std::exception& reason) {
        Log(Level::Error, "AutomaticMaterialsDeposit: not loaded: %s.", reason.what());
    } catch (...) {
        Log(Level::Error, "AutomaticMaterialsDeposit: not loaded.");
    }
    SettingsMenu.Stop();
    return false;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
    SettingsMenu.Stop();
}
