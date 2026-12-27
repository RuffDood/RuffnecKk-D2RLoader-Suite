// Bulk Skill Point Allocation 2: spends and refunds skill points in batches, through PluginSDK 0.6.0 services only.
//
// Spending: D2R sends one command per skill click; an outgoing command wrapper sends it on with the Ctrl amount.
// Refunding: a mouse press on a skill icon becomes a message to the host, which takes the ranks back with
// changeSkillRank. The host checks the request against its own copy of the player, so a guest cannot ask for more.
#include "config_file.hpp"
#include "rules.hpp"
#include "settings_page.hpp"

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/combat.h>
#include <D2RLPlugin/data_tables.h>
#include <D2RLPlugin/input.h>
#include <D2RLPlugin/network.h>
#include <D2RLPlugin/skills.h>
#include <D2RLPlugin/stats.h>
#include <D2RLPlugin/threads.h>
#include <D2RLPlugin/units.h>
#include <D2RLPlugin/widgets.h>

#include <RuffnecKk/iht/i_hate_tomls_client.h>

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <memory>
#include <new>
#include <vector>

namespace RuffnecKk::BulkSkill {
namespace {

namespace in = D2RL::Input;
namespace net = D2RL::Network;
namespace dt = D2RL::DataTables;
namespace un = D2RL::Units;
namespace wd = D2RL::Widgets;

const D2RL::PluginContext* Context{};
const D2RL::NetworkService* Network{};
const D2RL::InputService* Input{};
const D2RL::WidgetService* Widgets{};
const D2RL::ThreadService* Threads{};
const D2RL::UnitService* Units{};
const D2RL::SkillService* Skills{};
const D2RL::StatService* Stats{};
const D2RL::CombatService* Combat{};
const D2RL::DataTableService* Tables{};

LiveSettings::Snapshot<Settings> Running;
PluginMenu::Connection SettingsMenu;
net::ChannelHandle Channel{};
// The refund that waits for the message channel; a newer click replaces it. UI thread and connection callback.
constexpr std::uint64_t NoRefund = ~0ULL;
std::atomic<std::uint64_t> Waiting{NoRefund};

constexpr std::uint16_t RefundMessageId = 1;
constexpr std::uint32_t SkillPointStat = 5;

enum class Level { Info, Warn, Error };

template<class... Args>
void Log(Level level, const char* format, Args... args) noexcept {
    char line[768]{};
    std::snprintf(line, sizeof(line), format, args...);
    if (level == Level::Info) Context->LogInfo(line);
    else if (level == Level::Warn) Context->LogWarn(line);
    else Context->LogError(line);
}

// ---- Spending -------------------------------------------------------------------------------------------------------

// The loader's key state is as old as the last client update; Windows knows a Ctrl pressed since then.
auto CtrlHeld() noexcept -> bool {
    in::InputState state{.structSize = in::InputStateSize};
    return (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0
        || (Input->getInputState(Context, &state) == in::Result::Success && in::IsKeyHeld(state, VK_CONTROL));
}

auto __cdecl OnAllocate(const D2RL::PluginContext*, const net::OutgoingClientCommandRequest* request, void*) noexcept
    -> net::OutgoingClientCommandOutcome {
    const auto settings = Running.Read();
    const auto command = CtrlHeld() ? CtrlCommand(request->bytes, request->size, settings->pointsPerCtrlClick) : std::nullopt;
    if (command) {
        const auto skill = static_cast<unsigned>((*command)[1] | (*command)[2] << 8);
        if (request->callNextWith(request, command->data(), CommandSize) == net::OutgoingClientCommandCallNextError) {
            Log(Level::Warn, "BulkSkill: the Ctrl amount was refused for skill %u; this click spends D2R's own amount.", skill);
        } else if (settings->diagnostics) {
            Log(Level::Info, "BulkSkill: Ctrl + click on skill %u asks for %d points.", skill, settings->pointsPerCtrlClick);
        }
    }
    // After callNextWith this reports that result; without it, D2R's own command goes out.
    return net::OutgoingClientCommandOutcome::PassThrough;
}

// ---- Refunding: the host --------------------------------------------------------------------------------------------

struct HostRefund {
    net::PeerHandle peer;
    RefundRequest request;
};

auto ReadColumn(const dt::RowView& row, const char* name, std::int64_t& number) noexcept -> bool {
    dt::ColumnInfo column{.structSize = dt::ColumnInfoSize};
    if (Tables->getColumnInfo(Context, row.tableId, name, &column) != dt::Result::Success) return false;
    dt::ColumnValue value{.structSize = dt::ColumnValueSize, .type = column.type};
    if (Tables->readColumn(Context, &row, &column, &value) != dt::Result::Success) return false;
    number = value.integer;
    return true;
}

// Whether the skill tree shows this Skills.txt row at `icon`.
auto IsAt(dt::Bank bank, const dt::RowView& skill, Position icon) noexcept -> bool {
    dt::RowView description{.structSize = dt::RowViewSize};
    std::int64_t link{}, page{}, column{}, row{};
    return ReadColumn(skill, "skilldesc", link) && link >= 0
        && Tables->getRow(Context, bank, dt::TableId::SkillDesc, static_cast<std::uint32_t>(link), &description) == dt::Result::Success
        && ReadColumn(description, "SkillPage", page) && ReadColumn(description, "SkillColumn", column) && ReadColumn(description, "SkillRow", row)
        && page == icon.page && column == icon.column && row == icon.row;
}

struct LearnedList {
    std::vector<Learned> skills;
    bool failed{};
};

auto __cdecl CollectSkill(const D2RL::PluginContext*, const D2RL::Skills::SkillEntry* entry, void* userData) noexcept -> un::Visit {
    auto& list = *static_cast<LearnedList*>(userData);
    if ((entry->flags & D2RL::Skills::SkillFromItem) != 0 || entry->baseLevel <= 0) return un::Visit::Continue;
    try {
        list.skills.push_back({static_cast<int>(entry->skillId), entry->baseLevel});
    } catch (...) {
        list.failed = true;
        return un::Visit::Stop;
    }
    return un::Visit::Continue;
}

// Returns why nothing was refunded, or null when the refund was made.
auto Refund(const HostRefund& refund) -> const char* {
    const auto settings = Running.Read();
    if (!settings->refundEnabled) return "refunds are off on the host";
    D2RL::PlayerHandle player{};
    D2RL::UnitHandle unit{};
    if (Network->getPeerPlayer(Context, Channel, refund.peer, &player) != net::Result::Success
        || Units->handleFromPlayer(Context, player, &unit) != un::Result::Success) return "the player was not found";
    un::PlayerInfo info{.structSize = un::PlayerInfoSize};
    dt::Bank bank{};
    if (Units->getPlayerInfo(Context, unit, &info) != un::Result::Success || Tables->getUnitBank(Context, unit, &bank) != dt::Result::Success) {
        return "the player could not be read";
    }
    LearnedList list;
    std::uint32_t count{};
    if (Skills->forEachSkill(Context, unit, CollectSkill, &list, &count) != un::Result::Success || list.failed) return "the skills could not be read";
    const auto icon = refund.request.icon;
    int skill = -1;
    for (auto& entry : list.skills) {
        dt::RowView row{.structSize = dt::RowViewSize};
        std::int64_t owner{};
        if (Tables->getRow(Context, bank, dt::TableId::Skills, static_cast<std::uint32_t>(entry.id), &row) != dt::Result::Success
            || !ReadColumn(row, "charclass", owner)) return "Skills.txt could not be read";
        if (owner == static_cast<std::int64_t>(info.classId) && IsAt(bank, row, icon)) skill = entry.id;
        constexpr const char* Needs[]{"reqskill1", "reqskill2", "reqskill3"};
        for (std::size_t index = 0; index < std::size(Needs); ++index) {
            std::int64_t needed{};
            if (!ReadColumn(row, Needs[index], needed)) return "Skills.txt could not be read";
            entry.needs[index] = static_cast<int>(static_cast<std::int16_t>(needed));  // an empty cell is 0xFFFF or -1
        }
    }
    if (skill < 0) return "the player has no points in it";
    const auto ranks = RanksToRemove(list.skills, skill, refund.request.action, settings->batchPoints);
    if (ranks == 0) return "another invested skill needs its last point";
    std::int32_t before{}, after{}, rank{};
    (void)Stats->readStat(Context, unit, SkillPointStat, 0, D2RL::Stats::ValueKind::Base, &before);
    const auto result = Combat->changeSkillRank(Context, unit, static_cast<std::uint32_t>(skill), -ranks, D2RL::Combat::RankUsePoints, &rank);
    if (result != D2RL::Combat::Result::Success) {
        Log(Level::Warn, "BulkSkill: the loader refused to take %d ranks from skill %d (result %u).", ranks, skill, static_cast<unsigned>(result));
        return "the loader refused";
    }
    (void)Stats->readStat(Context, unit, SkillPointStat, 0, D2RL::Stats::ValueKind::Base, &after);
    Log(Level::Info, "BulkSkill: refund skill=%d rank=%d->%d points=%d->%d.", skill, rank + ranks, rank, before, after);
    return nullptr;
}

void __cdecl RunRefund(const D2RL::PluginContext*, void* userData) noexcept {
    const std::unique_ptr<HostRefund> refund(static_cast<HostRefund*>(userData));
    const char* reason = "out of memory";
    try { reason = Refund(*refund); } catch (...) {}
    if (reason != nullptr && Running.Read()->diagnostics) {
        const auto icon = refund->request.icon;
        Log(Level::Info, "BulkSkill: no refund for the icon at page %u, column %u, row %u: %s.", static_cast<unsigned>(icon.page),
            static_cast<unsigned>(icon.column), static_cast<unsigned>(icon.row), reason);
    }
}

void __cdecl OnHostMessage(const D2RL::PluginContext*, net::ChannelHandle, net::PeerHandle peer, std::uint16_t message, const void* data,
    std::uint32_t size, void*) noexcept {
    const auto request = Decode(static_cast<const std::uint8_t*>(data), size);
    if (message != RefundMessageId || !request) return;
    // Work still queued when the game ends is dropped without a call, and its few bytes with it.
    auto* refund = new (std::nothrow) HostRefund{peer, *request};
    if (refund != nullptr && Threads->runOnGameThread(Context, RunRefund, refund) != D2RL::Threads::Result::Success) delete refund;
}

// ---- Refunding: the player's side -----------------------------------------------------------------------------------

auto Send(RefundRequest request) noexcept -> net::Result {
    const auto message = Encode(request);
    return Network->sendToHost(Context, Channel, RefundMessageId, message.data(), static_cast<std::uint32_t>(message.size()));
}

void __cdecl OnConnection(const D2RL::PluginContext*, const net::ConnectionEvent* event, void*) noexcept {
    if (event->state == net::ConnectionState::Connecting) return;
    const auto waiting = Waiting.exchange(NoRefund);
    if (event->state == net::ConnectionState::Rejected) {
        Log(Level::Warn, "BulkSkill: the host has no matching refund support (reason %u).", static_cast<unsigned>(event->reason));
    } else if (event->state == net::ConnectionState::Connected && waiting != NoRefund) {
        if (const auto request = Decode(reinterpret_cast<const std::uint8_t*>(&waiting), sizeof(RefundMessage))) (void)Send(*request);
    }
}

void AskForRefund(RefundRequest request) noexcept {
    const auto sent = Send(request);
    if (sent == net::Result::Success) return;
    if (sent != net::Result::NotConnected) {
        Log(Level::Warn, "BulkSkill: the refund request could not be sent (result %u).", static_cast<unsigned>(sent));
        return;
    }
    std::uint64_t waiting{};
    const auto message = Encode(request);
    std::memcpy(&waiting, message.data(), message.size());
    Waiting.store(waiting);
    const auto connecting = Network->connectToHost(Context, Channel);
    if (connecting != net::Result::Success && connecting != net::Result::Busy) {  // Busy: an earlier request is on its way
        Log(Level::Warn, "BulkSkill: the refund request could not reach the host (result %u).", static_cast<unsigned>(connecting));
    }
}

// UI thread. The skill tree icon under the pointer.
auto IconUnderPointer() noexcept -> std::optional<Position> {
    wd::UiFocus focus{.structSize = wd::UiFocusSize};
    if (Widgets->getUiFocus(Context, &focus) != wd::Result::Success || std::string_view(focus.hovered.panelName) != "SkillsTreePanel") return std::nullopt;
    return ParseIcon(focus.hovered.widgetName);
}

auto __cdecl OnMouse(const D2RL::PluginContext*, in::InputEvent* event, void*) noexcept -> in::InputEventResult {
    if (event->kind != in::InputEventKind::Down || event->code < static_cast<std::uint32_t>(Button::Right)) return in::InputEventResult::Native;
    const auto settings = Running.Read();
    if (!settings->refundEnabled) return in::InputEventResult::Native;
    const auto held = [event](in::ModifierState left, in::ModifierState right) {
        return (event->modifiers & (static_cast<std::uint32_t>(left) | static_cast<std::uint32_t>(right))) != 0;
    };
    using enum in::ModifierState;
    const auto modifiers = (held(LeftControl, RightControl) ? 1U : 0U) | (held(LeftShift, RightShift) ? 2U : 0U) | (held(LeftAlt, RightAlt) ? 4U : 0U);
    const auto action = Match(*settings, event->code, modifiers);
    if (!action) return in::InputEventResult::Native;
    const auto icon = IconUnderPointer();
    if (!icon) return in::InputEventResult::Native;
    AskForRefund({*icon, *action});
    return in::InputEventResult::Consume;
}


// ---- Settings -------------------------------------------------------------------------------------------------------

// The settings file in use. Set once at load.
std::filesystem::path SettingsPath;

auto DefaultDocument() -> std::string {
    HMODULE self{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&Context), &self);
    const auto found = FindResourceW(self, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));
    const auto loaded = found != nullptr ? LoadResource(self, found) : nullptr;
    if (loaded == nullptr) throw std::runtime_error("the default settings are missing from the DLL");
    return {static_cast<const char*>(LockResource(loaded)), SizeofResource(self, found)};
}

// Finds the settings file. Without one, writes it: beside the oldest releases' JSON file with its values, else the defaults.
void LoadSettings() {
    constexpr const wchar_t* Name = L"BulkSkillPointAllocation.toml";
    const auto folders = ConfigFile::Find(*Context);
    SettingsPath = ConfigFile::First(folders, Name);
    if (SettingsPath.empty()) {
        auto document = DefaultDocument();
        SettingsPath = ConfigFile::First(folders, L"BulkSkillPointAllocation.json");
        if (SettingsPath.empty()) {
            SettingsPath = folders.own / Name;
        } else {
            const auto old = ParseOldJson(ConfigFile::Read(SettingsPath));
            for (const char* key : {"enabled", "skillPointsPerCtrlClick", "diagnostics"}) document = LiveSettings::Edit(document, key, *Page::Value(old, key));
            SettingsPath.replace_filename(Name);
        }
        if (!ConfigFile::Write(SettingsPath, document)) throw std::runtime_error("the file could not be written");
    }
    Running.Set(Parse(ConfigFile::Read(SettingsPath)));
}

bool __cdecl GetSetting(const char* key, char* out, std::uint32_t size, void*) noexcept {
    try {
        // `enabled` applies at the next start, so the page shows the file's value.
        const auto value = Page::Value(std::string_view(key) == "enabled" ? Parse(ConfigFile::Read(SettingsPath)) : *Running.Read(), key);
        if (!value || value->size() >= size) return false;
        std::memcpy(out, value->c_str(), value->size() + 1);
        return true;
    } catch (...) {
        return false;
    }
}

bool __cdecl SetSetting(const char* key, const char* value, char* error, std::uint32_t errorSize, void*) noexcept {
    try {
        if (!Page::Value(Settings{}, key)) throw std::invalid_argument("Unknown setting.");
        LiveSettings::Change(Running, ConfigFile::Read(SettingsPath), key, value, [](std::string_view text) { return Parse(text); },
            [](const std::string& text) { return ConfigFile::Write(SettingsPath, text); });
        return true;
    } catch (const std::exception& reason) {
        if (error != nullptr && errorSize != 0) std::snprintf(error, errorSize, "%s", reason.what());
    } catch (...) {
        if (error != nullptr && errorSize != 0) std::snprintf(error, errorSize, "The setting could not be changed.");
    }
    return false;
}

// ---- Load -----------------------------------------------------------------------------------------------------------

template<class Service>
auto Query(const Service*& service, std::uint32_t needed) noexcept -> bool {
    return Context->QueryService(&service) == D2RL::ServiceQueryResult::Success && service->serviceSize >= needed;
}

// Each returns why the feature is off, or null when it is on.
auto StartSpending() noexcept -> const char* {
    if (!Query(Network, D2RL::NetworkServiceWrapOutgoingClientCommandFieldEnd) || !Query(Input, D2RL::InputServiceGetInputStateFieldEnd)) {
        return "a loader service is missing";
    }
    const net::OutgoingClientCommandWrapperRegistration wrapper{
        .structSize = net::OutgoingClientCommandWrapperRegistrationSize, .opcode = AllocateSkillOpcode, .callback = OnAllocate};
    net::OutgoingClientCommandWrapperHandle handle{};
    return Network->wrapOutgoingClientCommand(Context, &wrapper, &handle) == net::Result::Success ? nullptr : "the command wrapper was refused";
}

auto StartRefunding() noexcept -> const char* {
    if (!Query(Network, D2RL::NetworkServiceGetPeerPlayerFieldEnd) || !Query(Input, D2RL::InputServiceRegisterInputListenerFieldEnd)
        || !Query(Widgets, D2RL::WidgetServiceGetUiFocusFieldEnd) || !Query(Threads, D2RL::ThreadServiceRequiredSize)
        || !Query(Units, D2RL::UnitServiceRequiredSize) || !Query(Skills, D2RL::SkillServiceForEachSkillFieldEnd)
        || !Query(Stats, D2RL::StatServiceReadStatFieldEnd) || !Query(Combat, D2RL::CombatServiceChangeSkillRankFieldEnd)
        || !Query(Tables, D2RL::DataTableServiceReadColumnFieldEnd)) return "a loader service is missing";
    const net::ChannelRegistration channel{.structSize = net::ChannelRegistrationSize,
        .localChannelId = 1,
        .compatibilityToken = 0x32304150534B4252ULL,  // "RBKSPA02"
        .hostMessage = OnHostMessage,
        .connectionState = OnConnection};
    if (Network->registerChannel(Context, &channel, &Channel) != net::Result::Success) return "the message channel was refused";
    const in::InputListenerRegistration listener{.structSize = in::InputListenerRegistrationSize,
        .stage = in::InputStage::First,
        .devices = static_cast<std::uint32_t>(in::InputDeviceMask::Mouse),
        .events = static_cast<std::uint32_t>(in::InputEventMask::MouseButton),
        .callback = OnMouse};
    in::ListenerHandle handle{};
    return Input->registerInputListener(Context, &listener, &handle) == in::Result::Success ? nullptr : "the mouse listener was refused";
}

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-bulk-skill-point-allocation",
    .name = "Bulk Skill Point Allocation",
    .version = "2.0.0",
    .author = "RuffnecKk",
    .description = "Allocates and refunds skill points with configurable mouse controls.",
    .flags = D2RL::PluginFlags::Shared,
};

}  // namespace
}  // namespace RuffnecKk::BulkSkill

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* { return &RuffnecKk::BulkSkill::Info; }

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
    using namespace RuffnecKk::BulkSkill;
    Context = context;
    try {
        LoadSettings();
    } catch (const std::exception& reason) {
        Log(Level::Error, "BulkSkill: not loaded, settings refused: %s. File: %ls", reason.what(), SettingsPath.c_str());
        return false;
    }
    const auto* build = D2RL::GetBuildName(Context);
    Log(Level::Info, "BulkSkill 2.0.0 on D2R %s: settings from %ls", build != nullptr ? build : "(unknown)", SettingsPath.c_str());
    (void)SettingsMenu.Start(Context, Page::Schema, GetSetting, SetSetting, nullptr);
    const auto settings = Running.Read();
    if (!settings->enabled) {
        Log(Level::Info, "BulkSkill 2.0.0: off in the settings.");
        return true;
    }
    const auto report = [](const char* feature, const char* off) {
        Log(off == nullptr ? Level::Info : Level::Error, "BulkSkill 2.0.0: %s %s%s.", feature, off == nullptr ? "on" : "off: ", off == nullptr ? "" : off);
    };
    report("Ctrl + click batches", StartSpending());
    report("refunds", StartRefunding());
    return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept { RuffnecKk::BulkSkill::SettingsMenu.Stop(); }
