// Remote Stash 3: the stash opens from anywhere, through PluginSDK 0.6.0 services.
//
// The panel, the shortcut, the button, the commands and the gold all use SDK services. One native hook is left: the
// server's check that a player stands next to the stash (no service covers it). It lets a stash cell pass only while
// one of the item commands below runs. One native call is redirected, so walking does not close a remote stash.
#include "gold.hpp"
#include "policy.hpp"
#include "resource_ids.h"
#include "settings_page.hpp"

#include <D2RLPlugin/api.h>
#include <RuffnecKk/iht/i_hate_tomls_client.h>
#include <RuffnecKk/live_settings.hpp>

#include <Windows.h>

#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {

using namespace ruffneckk::remote_stash;
namespace cc = D2RL::ClientCommands;
namespace in = D2RL::Input;
namespace net = D2RL::Network;
namespace ui = D2RL::Panels;
namespace un = D2RL::Units;
namespace st = D2RL::Stats;
namespace wg = D2RL::Widgets;

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-remote-stash",
    .name = "Remote Stash",
    .version = "3.0.0",
    .author = "RuffnecKk",
    .description = "Opens the native personal and shared stash from anywhere.",
    .flags = D2RL::PluginFlags::Shared | D2RL::PluginFlags::NativeHooks,
};

constexpr std::uint32_t MinimumLoader = 0x010402;  // D2RLoader 1.4.2
constexpr std::uint32_t MaximumConfigBytes = 65536;
constexpr std::uintmax_t MaximumSpriteBytes = 64U * 1024U * 1024U;
constexpr std::int32_t StashPage = 4;
constexpr std::uint32_t StatGold = 14, StatGoldBank = 15;

constexpr char LayoutPath[] = "data/global/ui/layouts/ruffneckk-remote-stash/inventory-button.json";
constexpr char StringsPath[] = "data/local/lng/strings/d2rloader/ruffneckk-remote-stash/strings.json";
constexpr char SpritePath[] = "data/hd/global/ui/d2rloader/ruffneckk-remote-stash/inventory-button.sprite";
constexpr char LowendSpritePath[] = "data/hd/global/ui/d2rloader/ruffneckk-remote-stash/inventory-button.lowend.sprite";
constexpr wchar_t ModButtonConfig[] = L"data/global/ui/layouts/ruffneckk-remote-stash/button.toml";
constexpr char ButtonWidget[] = "ruffneckk-remote-stash/inventory-button";
// The names in playerinventory*layout(hd).json. A game has one of the two.
constexpr std::array InventoryPanels{"PlayerInventoryExpansionLayout", "PlayerInventoryOriginalLayout"};

const D2RL::PluginContext* Context{};
const D2RL::PanelService* Panels{};
const D2RL::NetworkService* Network{};
const D2RL::InputService* Input{};
const D2RL::ResourceService* Resources{};
const D2RL::SharedEventService* Events{};
const D2RL::WidgetService* Widgets{};
const D2RL::UnitService* UnitApi{};
const D2RL::StatService* StatApi{};
const D2RL::InventoryService* InventoryApi{};
const D2RL::ThreadService* Threads{};

RuffnecKk::LiveSettings::Snapshot<HotkeyConfig> Running;
HotkeyConfig Boot;
std::filesystem::path ActiveMpqRoot;
PluginMenu::Connection SettingsMenu;
std::string SettingsSchema;
std::atomic<std::uint64_t> OpenPanels{};
std::atomic<bool> ItemsReady{}, GoldReady{}, ButtonReady{}, ShortcutReady{}, WalkReady{}, HoldReady{};
std::atomic<bool> RemoteOpen{};  // the open stash was opened by this plugin
std::atomic<std::uint32_t> RemoteItems{}, RemoteGold{}, GoldRefused{};
std::atomic<bool> PlacementLogged{}, PlacementFailed{};

enum class Level : std::uint8_t { Info, Warn, Error };

void Log(Level level, const char* format, ...) noexcept {
    char line[640];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (level == Level::Info) Context->LogInfo(line);
    else if (level == Level::Warn) Context->LogWarn(line);
    else Context->LogError(line);
}

template<class... Args>
void Trace(const char* format, Args... args) noexcept {
    if (Running.Read()->diagnostics) Log(Level::Info, format, args...);
}

// ---- Native: the three game functions the plugin needs -------------------------------------------------------------

struct Pattern {
    const char* name;
    std::array<std::int16_t, 40> bytes;  // -1 matches any byte
};
constexpr std::int16_t X = -1;
// bool (transaction, packet state, skip the distance check): the storage page is at packet state +4
constexpr Pattern StashRange{"stash range check", {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83,
    0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x41, 0x0F, 0xB6, 0xF0, 0x48, 0x8B, 0x09, 0x48, 0x8B, 0xFA, 0xE8, X, X, X, X, 0x83, 0xF8, 0x01,
    0x75, 0x27, 0x39, 0x07}};
// inventory* (unit, file, line)
constexpr Pattern UnitInventory{"unit inventory", {0x48, 0x89, 0x5C, 0x24, 0x18, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xF1,
    0x48, 0x85, 0xC9, 0x75, 0x13, 0x88, 0x4C, 0x24, 0x30, 0x48, 0x8D, 0x4C, 0x24, 0x30, 0xE8, X, X, X, X, 0x84, 0xC0, 0x74, 0x01,
    0xCC, 0x48, 0x8B, 0x9E}};

// void (unit, stat, value, layer), from its byte 14: a hook of the loader can own the first ones
constexpr std::uintptr_t SetUnitStatSkipped = 14;
constexpr Pattern SetUnitStat{"unit stat setter", {0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x40, 0x45, 0x0F, 0xB7, 0xE1, 0x45,
    0x8B, 0xF0, 0x8B, 0xF2, 0x48, 0x8B, 0xE9, 0x48, 0x85, 0xC9, 0x75, 0x2B, 0x88, 0x4C, 0x24, 0x70, 0x48, 0x8D, 0x4C, 0x24, 0x70,
    X, X, X, X, X, X}};

// The call that closes every window when the player clicks the ground: xor edx, edx; xor ecx, ecx; call; ...
constexpr std::uintptr_t WalkCloseCallAt = 4;
constexpr Pattern WalkClose{"walking close call", {0x33, 0xD2, 0x33, 0xC9, 0xE8, X, X, X, X, 0x48, 0x8B, 0x47, 0x08, 0x4C, 0x8D, 0x77,
    0x28, 0x49, 0x8B, 0x16, 0x33, 0xF6, X, X, X, X, X, X, X, X, X, X, X, X, X, X, X, X, X, X}};
constexpr std::array<std::uint8_t, 20> CloseWindowsStart{0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C,
    0x24, 0x18, 0x55, 0x41, 0x54, 0x41, 0x55};
using CloseWindowsFn = void(__fastcall*)(std::int32_t, std::int32_t);
CloseWindowsFn CloseWindows{};

// The function that clears D2R's mouse button state: xor eax, eax; six writes of eax or al; ret; padding
constexpr Pattern ClearMouse{"mouse state reset", {0x33, 0xC0, 0x89, 0x05, X, X, X, X, 0x89, 0x05, X, X, X, X, 0x88, 0x05, X, X, X, X,
    0x89, 0x05, X, X, X, X, 0x89, 0x05, X, X, X, X, 0x88, 0x05, X, X, X, X, 0xC3, 0xCC}};
struct MouseValue {
    std::uint8_t* at;
    std::size_t size;
};
std::array<MouseValue, 6> MouseState{};

using StashRangeFn = bool(__fastcall*)(void*, const void*, bool);
using UnitInventoryFn = const std::uint8_t*(__fastcall*)(void*, const char*, int);
StashRangeFn OriginalStashRange{};
UnitInventoryFn GetUnitInventory{};
using SetUnitStatFn = void(__fastcall*)(D2RL::Native::Unit*, std::int32_t, std::int32_t, std::int32_t);
SetUnitStatFn SetClientStat{};
thread_local bool RemoteItemCommand{};

// The address of the only match in the game's code, or 0
auto FindUnique(const Pattern& pattern) noexcept -> std::uintptr_t {
    const auto base = Context->exeBase;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<std::uint32_t>(dos->e_lfanew));
    const auto* section = IMAGE_FIRST_SECTION(nt);
    std::uintptr_t found{};
    std::uint32_t matches{};
    for (std::uint16_t i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if ((section->Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0 || section->Misc.VirtualSize < pattern.bytes.size()) continue;
        const auto* begin = reinterpret_cast<const std::uint8_t*>(base + section->VirtualAddress);
        const auto* last = begin + section->Misc.VirtualSize - pattern.bytes.size();
        const auto first = static_cast<int>(pattern.bytes[0]);
        for (const auto* at = begin; at <= last; ++at) {
            at = static_cast<const std::uint8_t*>(std::memchr(at, first, static_cast<std::size_t>(last - at) + 1));
            if (at == nullptr) break;
            std::size_t n = 1;
            while (n < pattern.bytes.size() && (pattern.bytes[n] == X || pattern.bytes[n] == at[n])) ++n;
            if (n == pattern.bytes.size()) {
                found = reinterpret_cast<std::uintptr_t>(at);
                ++matches;
            }
        }
    }
    if (matches == 1) return found;
    Log(Level::Error, "RemoteStash: the %s was found %u times, one expected.", pattern.name, matches);
    return 0;
}

bool __fastcall HookStashRange(void* transaction, const void* state, bool skip) noexcept {
    std::int32_t page{-1};
    if (RemoteItemCommand && state != nullptr) std::memcpy(&page, static_cast<const std::uint8_t*>(state) + 4, sizeof(page));
    if (page != StashPage || skip) return OriginalStashRange(transaction, state, skip);
    const bool accepted = OriginalStashRange(transaction, state, true);
    if (accepted) RemoteItems.fetch_add(1, std::memory_order_relaxed);
    return accepted;
}

// D2R clears its mouse state when a panel opens, which stops a player who walks with the button held. This puts the
// state back.
class HeldClick {
public:
    HeldClick() noexcept {
        for (std::size_t i = 0; active_ && i < MouseState.size(); ++i) std::memcpy(&saved_[i], MouseState[i].at, MouseState[i].size);
    }
    void Restore() const noexcept {
        for (std::size_t i = 0; active_ && i < MouseState.size(); ++i) std::memcpy(MouseState[i].at, &saved_[i], MouseState[i].size);
    }

private:
    const bool active_{HoldReady && Running.Read()->keepOpenWhileWalking};
    std::array<std::uint32_t, 6> saved_{};
};

// ---- Host: item and gold commands of any player, a TCP/IP guest's too ----------------------------------------------

auto __cdecl OnItemCommand(const D2RL::PluginContext*, const net::ClientCommandRequest* request, void*) noexcept
    -> net::ClientCommandOutcome {
    const bool outer = RemoteItemCommand;
    RemoteItemCommand = true;
    const auto result = request->callNext(request);
    RemoteItemCommand = outer;
    Trace("RemoteStash: item command 0x%02X from client %u, result %lld.", request->opcode, request->clientId,
          static_cast<long long>(result));
    return net::ClientCommandOutcome::PassThrough;
}

// D2R lists a player's shared tabs on the player's inventory (magic 0x1020304) at +0x68: owner unit id +0,
// remove-only +8, active +9, advanced stash +0xA, next +0x10. No SDK call names the owner unit of a tab.
struct SharedTab {
    std::uint32_t id;
    bool owned;
};
void __cdecl FindSharedTab(const D2RL::PluginContext*, D2RL::Native::Game*, D2RL::Native::Unit* player, void* user) noexcept {
    auto& tab = *static_cast<SharedTab*>(user);
    const auto* inventory = GetUnitInventory(player, "remote-stash", 0);
    std::uint32_t magic{};
    if (inventory != nullptr) std::memcpy(&magic, inventory, sizeof(magic));
    if (magic != 0x1020304) return;
    const std::uint8_t* node{};
    std::memcpy(&node, inventory + 0x68, sizeof(node));
    for (std::uint32_t left = 2048; node != nullptr && left != 0; --left) {
        std::uint32_t id{};
        std::memcpy(&id, node, sizeof(id));
        if (id == tab.id) {
            tab.owned = node[8] == 0 && node[9] != 0 && node[10] == 0;
            return;
        }
        std::memcpy(&node, node + 0x10, sizeof(node));
    }
}

// D2R sends a player's own gold to the client, but nothing tells it that a shared tab's gold changed, and the SDK does
// not write client stats. So the host answers the player's own Remote Stash, which updates the client's copy.
struct SharedGold {
    std::uint32_t stashId;
    std::int32_t gold;
};
constexpr std::uint16_t MessageHello = 1, MessageSharedGold = 2;
net::ChannelHandle Channel{};
std::array<std::atomic<net::PeerHandle>, 8> Peers{};
std::atomic<std::uint32_t> NextPeer{};

void __cdecl OnHostMessage(const D2RL::PluginContext*, net::ChannelHandle, net::PeerHandle peer, std::uint16_t message, const void*,
                           std::uint32_t, void*) noexcept {
    if (message != MessageHello) return;
    for (const auto& known : Peers) {
        if (known.load() == peer) return;
    }
    Peers[NextPeer.fetch_add(1) % Peers.size()].store(peer);
}

void TellSharedGold(std::uint32_t playerId, const SharedGold& update) noexcept {
    for (const auto& known : Peers) {
        const auto peer = known.load();
        D2RL::PlayerHandle player{};
        D2RL::UnitHandle unit = D2RL::InvalidUnitHandle;
        un::UnitInfo info{.structSize = un::UnitInfoSize};
        if (peer == net::InvalidPeerHandle || Network->getPeerPlayer(Context, Channel, peer, &player) != net::Result::Success
            || UnitApi->handleFromPlayer(Context, player, &unit) != un::Result::Success
            || UnitApi->getUnitInfo(Context, unit, &info) != un::Result::Success || info.identity.id != playerId) {
            continue;
        }
        const auto sent = Network->sendToClient(Context, Channel, peer, MessageSharedGold, &update, sizeof(update));
        if (sent != net::Result::Success) {
            Log(Level::Warn, "RemoteStash: player %u was not told the new shared gold (result %u); it shows after a new game.", playerId,
                static_cast<unsigned>(sent));
        }
        Trace("RemoteStash: shared gold sent to player %u, result %u.", playerId, static_cast<unsigned>(sent));
        return;
    }
    Trace("RemoteStash: player %u has no Remote Stash channel.", playerId);
}

void __cdecl WriteClientGold(const D2RL::PluginContext*, D2RL::Native::Game* game, D2RL::Native::Unit* unit, void* gold) noexcept {
    if (game == nullptr) SetClientStat(unit, StatGoldBank, *static_cast<const std::int32_t*>(gold), 0);
}
void __cdecl ApplySharedGold(const D2RL::PluginContext*, void* packed) noexcept {
    SharedGold update{};
    std::memcpy(&update, &packed, sizeof(update));
    const auto identity = un::Identity(D2RL::Lifecycle::UnitType::Player, update.stashId);
    D2RL::UnitHandle stash = D2RL::InvalidUnitHandle;
    auto result = UnitApi->handleFromIdentity(Context, &identity, &stash);
    if (result == un::Result::Success) result = UnitApi->withNativeUnit(Context, stash, WriteClientGold, &update.gold);
    Trace("RemoteStash: shared tab %u shows %d gold, result %u.", update.stashId, update.gold, static_cast<unsigned>(result));
}
void __cdecl OnClientMessage(const D2RL::PluginContext*, net::ChannelHandle, std::uint16_t message, const void* data, std::uint32_t size,
                             void*) noexcept {
    static_assert(sizeof(SharedGold) == sizeof(void*));
    if (message != MessageSharedGold || data == nullptr || size != sizeof(SharedGold)) return;
    void* packed{};
    SharedGold update{};
    std::memcpy(&update, data, sizeof(update));
    if (update.gold < 0) return;
    std::memcpy(&packed, data, sizeof(packed));
    // In a local game this runs on the game thread; the client's units belong to the UI thread
    (void)Threads->runOnUiThread(Context, ApplySharedGold, packed);
}
void __cdecl OnConnection(const D2RL::PluginContext*, const net::ConnectionEvent* event, void*) noexcept {
    if (event->state == net::ConnectionState::Connected) (void)Network->sendToHost(Context, Channel, MessageHello, nullptr, 0);
}
// Each game has its own connection, so this runs each time the stash opens
void ConnectChannel() noexcept {
    (void)Network->connectToHost(Context, Channel);
    (void)Network->sendToHost(Context, Channel, MessageHello, nullptr, 0);
}

// setStat can report a failure after the value is written, for example when only its effects are blocked. So a failure
// counts as written when the unit holds the new value.
auto SetGold(D2RL::UnitHandle unit, std::uint32_t stat, std::int32_t value) noexcept -> bool {
    const auto result = StatApi->setStat(Context, unit, stat, 0, value);
    if (result == st::Result::Success) return true;
    std::int32_t now{};
    const bool written = StatApi->readStat(Context, unit, stat, 0, st::ValueKind::Base, &now) == st::Result::Success && now == value;
    Log(Level::Warn, "RemoteStash: setting stat %u returned %u; the value was %s.", stat, static_cast<unsigned>(result),
        written ? "written" : "not written");
    return written;
}

// The loader refuses a gold transfer away from the stash and nothing can tell it otherwise, so the plugin does that
// transfer itself, under the same rules: the sender's own stash, the amounts the client showed, the gold limits.
auto MoveGold(const net::ClientCommandRequest& request) noexcept -> bool {
    cc::BankGoldCommand command{};
    if (request.bytes == nullptr || request.size != cc::BankGoldCommandSize) return false;
    std::memcpy(static_cast<void*>(&command), request.bytes, cc::BankGoldCommandSize);

    D2RL::UnitHandle player = D2RL::InvalidUnitHandle;
    un::UnitInfo info{.structSize = un::UnitInfoSize};
    if (UnitApi->handleFromPlayer(Context, request.player, &player) != un::Result::Success
        || UnitApi->getUnitInfo(Context, player, &info) != un::Result::Success || (info.flags & un::UnitDeadOrDying) != 0) {
        return false;
    }
    auto stash = player;
    const bool personal = command.stashId == info.identity.id;
    if (!personal) {
        SharedTab tab{command.stashId, false};
        const auto identity = un::Identity(D2RL::Lifecycle::UnitType::Player, command.stashId);
        if (UnitApi->withNativeUnit(Context, player, FindSharedTab, &tab) != un::Result::Success || !tab.owned
            || UnitApi->handleFromIdentity(Context, &identity, &stash) != un::Result::Success) {
            return false;
        }
    }

    gold::Balance now{};
    D2RL::Inventory::GoldLimits limits{.structSize = D2RL::Inventory::GoldLimitsSize};
    if (StatApi->readStat(Context, player, StatGold, 0, st::ValueKind::Base, &now.carried) != st::Result::Success
        || StatApi->readStat(Context, stash, StatGoldBank, 0, st::ValueKind::Base, &now.bank) != st::Result::Success
        || InventoryApi->getGoldLimits(Context, player, &limits) != D2RL::Inventory::Result::Success) {
        return false;
    }
    const gold::Balance claimed{static_cast<std::int32_t>(command.carriedGold), static_cast<std::int32_t>(command.bankGold)};
    const auto transfer = gold::Decode(command.amount);
    const auto plan = gold::Resolve(now, claimed, transfer, limits.carried, personal ? limits.personalStash : limits.sharedStashTab);
    if (!plan.valid) return false;

    // Take first, so a failure can never create gold. Then give, or put it back.
    const auto takeFrom = transfer.deposit ? player : stash;
    const auto giveTo = transfer.deposit ? stash : player;
    const auto takeStat = transfer.deposit ? StatGold : StatGoldBank;
    const auto giveStat = transfer.deposit ? StatGoldBank : StatGold;
    if (!SetGold(takeFrom, takeStat, transfer.deposit ? plan.after.carried : plan.after.bank)) return false;
    if (!SetGold(giveTo, giveStat, transfer.deposit ? plan.after.bank : plan.after.carried)) {
        const bool restored = SetGold(takeFrom, takeStat, transfer.deposit ? now.carried : now.bank);
        Log(Level::Error, "RemoteStash: a gold transfer of %d failed; the gold was %s.", transfer.amount,
            restored ? "put back" : "NOT put back");
        return false;
    }
    if (!personal) TellSharedGold(info.identity.id, {command.stashId, plan.after.bank});
    Trace("RemoteStash: remote %s of %d gold: carried %d -> %d, %s stash %d -> %d.", transfer.deposit ? "deposit" : "withdrawal",
          transfer.amount, now.carried, plan.after.carried, personal ? "personal" : "shared", now.bank, plan.after.bank);
    return true;
}

auto __cdecl OnGoldCommand(const D2RL::PluginContext*, const net::ClientCommandRequest* request, void*) noexcept
    -> net::ClientCommandOutcome {
    const auto result = request->callNext(request);
    // 1 is a refusal. The rest is a success, a retry by the host or an error. Another plugin's refusal looks the same.
    if (result != 1) return net::ClientCommandOutcome::PassThrough;
    if (MoveGold(*request)) {
        RemoteGold.fetch_add(1, std::memory_order_relaxed);
        return net::ClientCommandOutcome::Done;
    }
    GoldRefused.fetch_add(1, std::memory_order_relaxed);
    Trace("RemoteStash: gold command from client %u refused.", request->clientId);
    return net::ClientCommandOutcome::PassThrough;
}

// ---- Client: open, close, shortcut and button ----------------------------------------------------------------------

constexpr auto Bit(ui::StockPanel panel) noexcept -> std::uint64_t {
    return 1ULL << static_cast<std::uint32_t>(panel);
}
auto IsOpen(ui::StockPanel panel) noexcept -> bool {
    return (OpenPanels.load(std::memory_order_relaxed) & Bit(panel)) != 0;
}

// The windows that a click on the ground still closes beside a remote stash
constexpr std::array ClosedOnWalk{ui::StockPanel::CharacterSheet, ui::StockPanel::SkillTree, ui::StockPanel::HirelingInventory,
    ui::StockPanel::Vendor, ui::StockPanel::QuestLog, ui::StockPanel::Waypoints, ui::StockPanel::Party, ui::StockPanel::Trade,
    ui::StockPanel::HoradricCube, ui::StockPanel::Imbue, ui::StockPanel::ScrollOfInifuss};

void __fastcall CloseWindowsOnWalk(std::int32_t mode, std::int32_t secondary) noexcept {
    if (!RemoteOpen || !IsOpen(ui::StockPanel::Stash) || !Running.Read()->keepOpenWhileWalking) {
        CloseWindows(mode, secondary);
        return;
    }
    for (const auto panel : ClosedOnWalk) {
        if (IsOpen(panel)) (void)Panels->closeStockPanel(Context, panel);
    }
}

// The host tells the client to open the stash when the player uses the chest. A remote stash that is open then becomes
// the chest's stash, which closes on walking as usual.
constexpr std::uint8_t TradeActionOpenStash = 0x10;
void __cdecl OnTradeRequest(const D2RL::PluginContext*, const net::ServerCommandEvent* event, void*) noexcept {
    if (event->size < 2 || event->bytes[1] != TradeActionOpenStash) return;
    RemoteOpen = false;
    Trace("RemoteStash: the stash chest was used.");
}

enum class Source : std::uint8_t { Shortcut, Button, Console };

auto Toggle(Source source) noexcept -> bool {
    if (IsOpen(ui::StockPanel::Stash)) {
        const bool inventory = IsOpen(ui::StockPanel::PlayerInventory);
        const bool together = source == Source::Shortcut && Running.Read()->closeRemoteStashAndInventoryTogether;
        const auto closed = Panels->closeStockPanel(Context, ui::StockPanel::Stash);
        // The game may close Inventory with the stash
        if (inventory && together) (void)Panels->closeStockPanel(Context, ui::StockPanel::PlayerInventory);
        else if (inventory) (void)Panels->openStockPanel(Context, ui::StockPanel::PlayerInventory);
        if (closed == ui::Result::Success) {
            // The next UI notice can come later than the next click
            OpenPanels.fetch_and(~Bit(ui::StockPanel::Stash), std::memory_order_relaxed);
            RemoteOpen = false;
        }
        Trace("RemoteStash: close, result %u.", static_cast<unsigned>(closed));
        return closed == ui::Result::Success;
    }
    if (IsOpen(ui::StockPanel::Trade)) return false;
    const HeldClick held;
    if (IsOpen(ui::StockPanel::HoradricCube)) (void)Panels->closeStockPanel(Context, ui::StockPanel::HoradricCube);
    const auto opened = Panels->openStockPanel(Context, ui::StockPanel::Stash);
    if (opened == ui::Result::Success) {
        OpenPanels.fetch_or(Bit(ui::StockPanel::Stash), std::memory_order_relaxed);
        RemoteOpen = true;
    }
    if (source == Source::Shortcut) held.Restore();
    Trace("RemoteStash: open, result %u, thread %lu.", static_cast<unsigned>(opened), GetCurrentThreadId());
    return opened == ui::Result::Success;
}

auto __cdecl OnShortcut(const D2RL::PluginContext*, const in::ActionEvent* event, void*) noexcept -> in::ActionResult {
    const auto settings = Running.Read();
    const bool controller = event->device == in::InputDevice::Controller;
    if (!(controller ? settings->controllerEnabled : settings->hotkeyEnabled)) return in::ActionResult::Ignored;
    if (event->kind != in::ActionEventKind::Pressed) return in::ActionResult::Handled;
    return Toggle(Source::Shortcut) ? in::ActionResult::Handled : in::ActionResult::Ignored;
}

auto __cdecl OnUiMessage(const D2RL::PluginContext*, const D2RL::SharedEvents::UiMessageEvent* event, void*) noexcept
    -> D2RL::SharedEvents::UiMessageAction {
    using Action = D2RL::SharedEvents::UiMessageAction;
    if (event->target == nullptr || event->command == nullptr || event->text == nullptr
        || !IsRemoteStashUiMessage(event->target, event->command, event->text)) {
        return Action::Continue;
    }
    (void)Toggle(Source::Button);
    return Action::Consume;
}

auto FindRect(wg::WidgetHandle panel, const char* name) noexcept -> WidgetRect {
    wg::WidgetHandle widget = wg::InvalidHandle;
    wg::Rect rect{};
    if (Widgets->findWidget(Context, panel, name, &widget) != wg::Result::Success
        || Widgets->getWidgetRect(Context, widget, &rect) != wg::Result::Success) {
        return {};
    }
    return {rect.x, rect.y, rect.width, rect.height};
}

// The visible buttons of the Inventory, a mod's too, relative to the panel
struct TakenPlaces {
    wg::LayoutRect panel{.structSize = wg::LayoutRectSize};
    std::array<WidgetRect, 64> rects{};
    std::size_t count{};
};
auto __cdecl OnInventoryChild(const D2RL::PluginContext*, const wg::WidgetInfo* info, void* user) noexcept -> wg::Visit {
    auto& taken = *static_cast<TakenPlaces*>(user);
    const std::string_view type(info->typeName), name(info->name);
    wg::State state{};
    wg::LayoutRect rect{.structSize = wg::LayoutRectSize};
    if (info->widget == wg::InvalidHandle || type.find("Button") == std::string_view::npos || name == ButtonWidget
        || name == "remote_stash" || name == "ruffneckk_remote_stash_button"
        || Widgets->getWidgetState(Context, info->widget, &state) != wg::Result::Success || !state.visible
        || Widgets->getWidgetLayoutRect(Context, info->widget, &rect) != wg::Result::Success) {
        return wg::Visit::Continue;
    }
    const auto units = [&](float screen) { return static_cast<std::int32_t>(screen / taken.panel.scale); };
    const WidgetRect place{units(rect.x - taken.panel.x), units(rect.y - taken.panel.y), units(rect.width), units(rect.height)};
    Trace("RemoteStash: Inventory button \"%s\" at %d,%d, size %dx%d.", info->name, place.x, place.y, place.width, place.height);
    if (place.width > 0 && place.height > 0) taken.rects[taken.count++] = place;
    return taken.count < taken.rects.size() ? wg::Visit::Continue : wg::Visit::Stop;
}

void PlaceButton() noexcept {
    const auto settings = Running.Read();
    wg::WidgetHandle panel = wg::InvalidHandle, button = wg::InvalidHandle;
    for (const auto* name : InventoryPanels) {
        if (Widgets->findPanel(Context, name, &panel) == wg::Result::Success) break;
    }
    // The controller layout has no button: the child is for keyboard and mouse only
    if (panel == wg::InvalidHandle || Widgets->findWidget(Context, panel, ButtonWidget, &button) != wg::Result::Success) {
        Trace("RemoteStash: Inventory opened without the button (panel %s).", panel == wg::InvalidHandle ? "not found" : "found");
        return;
    }
    // Buttons that a mod added by hand for Remote Stash 0.x
    for (const auto* name : {"remote_stash", "ruffneckk_remote_stash_button"}) {
        wg::WidgetHandle legacy = wg::InvalidHandle;
        if (Widgets->findWidget(Context, panel, name, &legacy) == wg::Result::Success) {
            (void)Widgets->setWidgetVisible(Context, legacy, false);
        }
    }
    wg::Rect bounds{};
    PlacementResult place{};
    if (settings->inventoryButtonEnabled && Widgets->getWidgetRect(Context, panel, &bounds) == wg::Result::Success) {
        TakenPlaces taken;
        std::uint32_t children{};
        if (Widgets->getWidgetLayoutRect(Context, panel, &taken.panel) == wg::Result::Success && taken.panel.scale > 0.0F) {
            (void)Widgets->forEachChildWidget(Context, panel, OnInventoryChild, &taken, &children);
        }
        place = ResolveButtonPlacement(settings->button, {0, 0, bounds.width, bounds.height}, FindRect(panel, "grid"),
                                       FindRect(panel, "gold_button"), FindRect(panel, "gold_amount"),
                                       {taken.rects.data(), taken.count});
    }
    const wg::Rect target{place.rect.x, place.rect.y, place.rect.width, place.rect.height};
    const bool shown = place.valid && Widgets->setWidgetRect(Context, button, &target) == wg::Result::Success;
    (void)Widgets->setWidgetVisible(Context, button, shown);
    (void)Widgets->setWidgetEnabled(Context, button, shown);
    if (shown && !PlacementLogged.exchange(true)) {
        Log(Level::Info, "RemoteStash: button placed at %d,%d, size %dx%d (%s).", target.x, target.y, target.width, target.height,
            ButtonPlacementName(settings->button.placement));
    } else if (!shown && settings->inventoryButtonEnabled && !PlacementFailed.exchange(true)) {
        Log(Level::Warn, "RemoteStash: no usable place for the Inventory button; it stays hidden.");
    }
}

void __cdecl OnUiState(const D2RL::PluginContext*, const ui::UiStateEvent* event, void*) noexcept {
    OpenPanels.store(event->state->openStockPanels, std::memory_order_relaxed);
    if ((event->change == ui::UiChange::PanelClosed && event->stockPanel == ui::StockPanel::Stash)
        || event->state->mode != ui::UiMode::Game) {
        RemoteOpen = false;
    }
    if (GoldReady && event->change == ui::UiChange::PanelOpened && event->stockPanel == ui::StockPanel::Stash) ConnectChannel();
    if (ButtonReady && event->change == ui::UiChange::PanelOpened && event->stockPanel == ui::StockPanel::PlayerInventory) {
        PlaceButton();
    }
}

// ---- Configuration and button art ----------------------------------------------------------------------------------

auto LiveDocument() -> std::string {
    std::vector<char> bytes(MaximumConfigBytes);
    std::uint32_t required{};
    if (!Context->ReadConfig(bytes.data(), MaximumConfigBytes, &required)) {
        throw std::runtime_error("Cannot read the current configuration.");
    }
    return bytes.data();
}

auto Parse(std::string_view text) -> HotkeyConfig {
    HotkeyConfig config;
    std::string reason;
    if (!ParseConfig(text, config, reason)) throw std::invalid_argument(reason);
    return config;
}

// A mod can own the button's look: <mod>.mpq/data/global/ui/layouts/ruffneckk-remote-stash/button.toml
void LoadModButton(HotkeyConfig& config) {
    if (Context->activeMod == nullptr || Context->activeMod[0] == '\0') return;
    const auto path = [](const wchar_t* text) { return text != nullptr ? std::filesystem::path(text) : std::filesystem::path{}; };
    for (const auto& root : BuildActiveModMpqRoots(Context->activeMod, path(Context->modDirectory), path(Context->modSupportDirectory),
             path(Context->scopeRootDirectory), Context->loadScope == D2RL::LoadScope::Global)) {
        const auto file = root / ModButtonConfig;
        std::error_code error;
        if (!std::filesystem::exists(file, error)) {
            if (error && !IsMissingFilesystemEntryError(error)) throw std::runtime_error("the mod's button.toml cannot be read");
            continue;
        }
        const auto size = std::filesystem::file_size(file);
        std::string text(size < MaximumConfigBytes ? static_cast<std::size_t>(size) : 0, '\0');
        std::ifstream input(file, std::ios::binary);
        std::string reason;
        if (text.empty() || !input.read(text.data(), static_cast<std::streamsize>(text.size()))) {
            throw std::runtime_error("the mod's button.toml is empty, too large or unreadable");
        }
        if (!ParseMpqButtonConfig(text, config.button, reason)) throw std::runtime_error("the mod's button.toml: " + reason);
        ActiveMpqRoot = root;
        return;
    }
}

using Bytes = std::vector<std::uint8_t>;

auto Embedded(std::uint16_t id) -> Bytes {
    const auto module = reinterpret_cast<HMODULE>(&__ImageBase);
    const auto resource = FindResourceW(module, MAKEINTRESOURCEW(id), RT_RCDATA);
    const auto loaded = resource != nullptr ? LoadResource(module, resource) : nullptr;
    const auto* data = loaded != nullptr ? static_cast<const std::uint8_t*>(LockResource(loaded)) : nullptr;
    if (data == nullptr) throw std::runtime_error("an embedded resource is missing");
    return {data, data + SizeofResource(module, resource)};
}

auto ReadSprite(const std::string& configured) -> Bytes {
    std::filesystem::path path(configured);
    if (!ActiveMpqRoot.empty()) path = ActiveMpqRoot / path;
    else if (!path.is_absolute() && Context->pluginConfigPath != nullptr) {
        path = std::filesystem::path(Context->pluginConfigPath).parent_path() / path;
    }
    const auto size = std::filesystem::file_size(path);
    if (size == 0 || size > MaximumSpriteBytes) throw std::runtime_error("the sprite is empty or larger than 64 MiB");
    Bytes bytes(static_cast<std::size_t>(size));
    std::ifstream input(path, std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("the sprite cannot be read");
    }
    return bytes;
}

struct Art {
    Bytes sprite, lowend;
};

// Throws when a file or a frame number is wrong
auto LoadArt(const ButtonConfig& button) -> Art {
    Art art;
    if (button.spriteFile.empty()) {
        art = {Embedded(REMOTE_STASH_DEFAULT_SPRITE_RESOURCE_ID), Embedded(REMOTE_STASH_DEFAULT_LOWEND_SPRITE_RESOURCE_ID)};
    } else {
        art.sprite = ReadSprite(button.spriteFile);
        art.lowend = button.lowendSpriteFile.empty() ? art.sprite : ReadSprite(button.lowendSpriteFile);
    }
    for (const auto* bytes : {&art.sprite, &art.lowend}) {
        SpriteMetadata sprite{};
        if (!InspectSpA1Sprite(bytes->data(), bytes->size(), sprite) || !ButtonFramesFit(button, sprite.frameCount)) {
            throw std::runtime_error("the sprite header or a frame number is invalid");
        }
    }
    return art;
}

auto Register(const char* path, const void* bytes, std::size_t size) noexcept -> bool {
    const D2RL::Resources::ResourceRegistration resource{
        .structSize = D2RL::Resources::ResourceRegistrationSize, .path = path, .bytes = bytes, .byteCount = size};
    D2RL::Resources::RegistrationHandle handle = D2RL::Resources::InvalidHandle;
    return Resources->registerResource(Context, &resource, &handle) == D2RL::Resources::Result::Success;
}

// ---- Settings page of I Hate TOMLs (optional) ----------------------------------------------------------------------

bool __cdecl GetSetting(const char* key, char* out, std::uint32_t size, void*) noexcept {
    try {
        if (key == nullptr || out == nullptr || !LivePage::Known(key)) return false;
        const auto value = LivePage::Value(LivePage::RestartRequired(key) ? Parse(LiveDocument()) : *Running.Read(), key);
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
        const std::string_view name(key);
        const bool look = name.starts_with("button.");
        if (look && !ActiveMpqRoot.empty()) throw std::invalid_argument("This mod owns the button; edit its button.toml instead.");
        const auto document = LiveDocument();
        const auto before = Parse(document);
        auto base = document;
        namespace live = RuffnecKk::LiveSettings;
        if (!live::Scalar(document, "hotkey_enabled") && !live::Scalar(document, "inventory_button_enabled")) {
            // In this old form `enabled` meant the hotkey alone. Write what it meant before the first edit.
            base = live::Edit(base, "enabled", "true");
            base = live::Edit(base, "hotkey_enabled", before.hotkeyEnabled ? "true" : "false");
            base = live::Edit(base, "inventory_button_enabled", "true");
        }
        const auto edited = live::Edit(base, name, value);
        const auto saved = Parse(edited);
        if (look) (void)LoadArt(saved.button);
        auto next = *Running.Read();
        if (!LivePage::RestartRequired(name)) LivePage::Copy(next, saved, name);
        auto snapshot = std::make_shared<const HotkeyConfig>(std::move(next));
        if (!Context->WriteConfig(edited.c_str())) throw std::runtime_error("Cannot save; the running settings were kept.");
        Running.Publish(std::move(snapshot));
        return true;
    } catch (const std::exception& reason) {
        if (error != nullptr && errorSize != 0) std::snprintf(error, errorSize, "%s", reason.what());
    } catch (...) {
        if (error != nullptr && errorSize != 0) std::snprintf(error, errorSize, "The setting could not be changed.");
    }
    return false;
}

// ---- Load ----------------------------------------------------------------------------------------------------------

template<class Service>
auto Query(const Service*& service, std::uint32_t needed) noexcept -> bool {
    if (Context->QueryService(&service) == D2RL::ServiceQueryResult::Success && service->serviceSize >= needed) return true;
    service = nullptr;
    return false;
}

auto StartItems() noexcept -> const char* {
    const auto at = FindUnique(StashRange);
    if (at == 0) return "the stash range check was not found";
    const net::ClientCommandWrapperSetRegistration items{
        .structSize = net::ClientCommandWrapperSetRegistrationSize,
        .priority = 1000,
        .opcodes = cc::MakeOpcodeMask(cc::SwapItemSharedStashOpcode, cc::OperateItemOpcode, cc::InsertItemInvGridOpcode,
            cc::RemoveItemInvGridOpcode, cc::SwapItemInvGridOpcode, cc::StackItemOpcode, cc::DisplaceItemsOpcode, cc::UseItemOpcode,
            cc::InsertItemItemInvOpcode, cc::InvAddScrollToBookOpcode, cc::InsertSharedStashItemOpcode, cc::RemoveSharedStashItemOpcode,
            cc::GiveToHireableOpcode, cc::GridToBeltOpcode, cc::GridToGridOpcode, cc::GridSharedStashTransactionOpcode,
            cc::GridToBodyOpcode, cc::GridToBodyRemoveOppositeOpcode, cc::BodyToGridOpcode, cc::SwapGridToBodyOpcode,
            cc::DoubleSwapGridToBodyOpcode, cc::GridHireableTransactionOpcode, cc::BodyOrGridToGroundOpcode, cc::BeltToGridOrGroundOpcode,
            cc::OperateItemToCubeOpcode, cc::QuickDisplaceItemsOpcode, cc::AdvancedStashItemOpcode, cc::TransmuteOpcode,
            cc::RearrangeInventoryOpcode),
        .callback = OnItemCommand,
    };
    net::ClientCommandWrapperHandle handle{};
    if (Network->wrapClientCommandSet(Context, &items, &handle) != net::Result::Success) return "the item commands were not wrapped";
    // The hook comes last: a load that fails must not leave it behind
    std::array<std::uint8_t, 28> expected{};
    for (std::size_t i = 0; i < expected.size(); ++i) expected[i] = static_cast<std::uint8_t>(StashRange.bytes[i]);
    if (!Context->InstallInlineHook(D2RL::MakeInlineHook(at - Context->exeBase, expected.data(), static_cast<std::uint32_t>(expected.size()),
            reinterpret_cast<void*>(HookStashRange), reinterpret_cast<void**>(&OriginalStashRange)))) {
        return "the stash range check was not hooked";
    }
    return nullptr;
}

auto StartWalk() noexcept -> const char* {
    const auto found = FindUnique(WalkClose);
    if (found == 0) return "the walking close call was not found";
    const auto at = found + WalkCloseCallAt;
    std::array<std::uint8_t, 5> call{};
    std::memcpy(call.data(), reinterpret_cast<const void*>(at), call.size());
    std::int32_t distance{};
    std::memcpy(&distance, call.data() + 1, sizeof(distance));
    const auto target = at + call.size() + static_cast<std::intptr_t>(distance);
    // The bytes read above are the ones of the pattern, so only the target is left to check
    if (std::memcmp(reinterpret_cast<const void*>(target), CloseWindowsStart.data(), CloseWindowsStart.size()) != 0) {
        return "the function that closes the windows is not the known one";
    }
    const net::ServerCommandObserverRegistration chest{
        .structSize = net::ServerCommandObserverRegistrationSize,
        .opcodes = cc::MakeOpcodeMask(D2RL::ServerCommands::TradeRequestOpcode),
        .callback = OnTradeRequest,
    };
    net::ServerCommandObserverHandle watching{};
    if (Network->observeServerCommands(Context, &chest, &watching) != net::Result::Success) return "the stash chest cannot be watched";
    CloseWindows = reinterpret_cast<CloseWindowsFn>(target);
    return Context->PatchRel32(at - Context->exeBase, call.data(), static_cast<std::uint32_t>(call.size()),
                               reinterpret_cast<std::uintptr_t>(CloseWindowsOnWalk) - Context->exeBase,
                               static_cast<std::uint32_t>(call.size()), D2RL::Rel32PatchKind::Call)
        ? nullptr : "the walking close call was not redirected";
}

auto StartHold() noexcept -> const char* {
    const auto found = FindUnique(ClearMouse);
    if (found == 0) return "the mouse state reset was not found";
    for (std::size_t i = 0; i < MouseState.size(); ++i) {
        const auto write = found + 2 + i * 6;  // opcode, operand kind, distance from the next instruction
        std::int32_t distance{};
        std::memcpy(&distance, reinterpret_cast<const void*>(write + 2), sizeof(distance));
        const bool byte = *reinterpret_cast<const std::uint8_t*>(write) == 0x88;
        MouseState[i] = {reinterpret_cast<std::uint8_t*>(write + 6 + static_cast<std::intptr_t>(distance)), byte ? 1U : 4U};
    }
    return nullptr;
}

auto StartGold() noexcept -> const char* {
    if (!Query(UnitApi, D2RL::UnitServiceWithNativeUnitFieldEnd) || !Query(StatApi, D2RL::StatServiceSetStatFieldEnd)
        || !Query(InventoryApi, D2RL::InventoryServicePlacesFieldEnd) || !Query(Threads, D2RL::ThreadServiceRequiredSize)) {
        return "a unit, stat, inventory or thread service is missing";
    }
    GetUnitInventory = reinterpret_cast<UnitInventoryFn>(FindUnique(UnitInventory));
    if (GetUnitInventory == nullptr) return "the unit inventory function was not found";
    const auto setter = FindUnique(SetUnitStat);
    if (setter == 0) return "the unit stat setter was not found";
    // The entry is a jump of the loader, or the game's own first instruction
    const auto* entry = reinterpret_cast<const std::uint8_t*>(setter - SetUnitStatSkipped);
    if (!(entry[0] == 0xFF && entry[1] == 0x25) && entry[0] != 0xE9 && !(entry[0] == 0x48 && entry[1] == 0x89)) {
        return "the unit stat setter starts with unknown code";
    }
    SetClientStat = reinterpret_cast<SetUnitStatFn>(setter - SetUnitStatSkipped);
    const net::ChannelRegistration channel{
        .structSize = net::ChannelRegistrationSize,
        .localChannelId = 1,
        .compatibilityToken = 0x0003'0000,
        .hostMessage = OnHostMessage,
        .clientMessage = OnClientMessage,
        .connectionState = OnConnection,
    };
    if (Network->registerChannel(Context, &channel, &Channel) != net::Result::Success) return "the message channel was refused";
    const net::ClientCommandWrapperRegistration bank{
        .structSize = net::ClientCommandWrapperRegistrationSize, .opcode = cc::BankGoldOpcode, .callback = OnGoldCommand};
    net::ClientCommandWrapperHandle handle{};
    return Network->wrapClientCommand(Context, &bank, &handle) == net::Result::Success ? nullptr : "the gold command was not wrapped";
}

auto StartButton() -> const char* {
    if (!Query(Widgets, D2RL::WidgetServiceGetWidgetLayoutRectFieldEnd) || !Query(Resources, D2RL::ResourceServiceRequiredSize)
        || Context->QueryService(&Events) != D2RL::ServiceQueryResult::Success) {
        return "a widget, resource or event service is missing";
    }
    Art art;
    try {
        art = LoadArt(Boot.button);
    } catch (const std::exception& reason) {
        Log(Level::Warn, "RemoteStash: the configured button art is not used (%s).", reason.what());
        const ButtonConfig standard;
        Boot.button.spriteFile.clear();
        Boot.button.lowendSpriteFile.clear();
        Boot.button.width = standard.width;
        Boot.button.height = standard.height;
        Boot.button.normalFrame = standard.normalFrame;
        Boot.button.pressedFrame = standard.pressedFrame;
        Boot.button.disabledFrame = standard.disabledFrame;
        Boot.button.hoveredFrame = standard.hoveredFrame;
        Running.Set(Boot);
        art = LoadArt(Boot.button);
    }
    const auto strings = Embedded(REMOTE_STASH_STRINGS_RESOURCE_ID);
    const auto layout = BuildButtonLayoutJson(Boot.button);
    if (!Register(StringsPath, strings.data(), strings.size()) || !Register(SpritePath, art.sprite.data(), art.sprite.size())
        || !Register(LowendSpritePath, art.lowend.data(), art.lowend.size()) || !Register(LayoutPath, layout.data(), layout.size())) {
        return "a button resource was refused";
    }
    const D2RL::SharedEvents::UiMessageListener click{
        .structSize = D2RL::SharedEvents::UiMessageListenerSize, .priority = 1000, .callback = OnUiMessage};
    D2RL::SharedEvents::ListenerHandle listener{};
    if (Events->registerUiMessageListener(Context, &click, &listener) != D2RL::SharedEvents::Result::Success) {
        return "the button's click listener was refused";
    }
    // Mouse only: a new focus stop in the controller Inventory could break its D-pad path
    const ui::ChildLayoutRegistration child{
        .structSize = ui::ChildLayoutRegistrationSize,
        .flags = ui::ChildLayoutFlags::KeyboardMouseOnly,
        .stockPanel = ui::StockPanel::PlayerInventory,
        .localId = "inventory-button",
    };
    ui::ChildLayoutHandle handle{};
    return Panels->registerChildLayout(Context, &child, &handle) == ui::Result::Success ? nullptr : "the button layout was refused";
}

auto StartShortcut() noexcept -> const char* {
    if (!Query(Input, D2RL::InputServiceRequiredSize)) return "the input service is missing";
    const auto& key = Boot.hotkey;
    const in::ActionRegistration action{
        .structSize = in::ActionRegistrationSize,
        .logicalId = "toggle-remote-stash",
        .displayName = "Toggle Remote Stash",
        .category = "RuffnecKk Suite",
        .defaultPrimary = {static_cast<in::Key>(key.virtualKey), static_cast<in::Modifier>(ModifierIndex(key))},
        .callback = OnShortcut,
        .defaultController = {.button = in::ControllerButton::LeftStick, .holdButton = in::ControllerButton::LeftBumper},
        .context = in::ActionContext::World,
    };
    in::ActionHandle handle{};
    return Input->registerAction(Context, &action, &handle) == in::Result::Success ? nullptr : "the shortcut was refused";
}

auto Report(const char* feature, const char* reason) noexcept -> bool {
    if (reason == nullptr) Log(Level::Info, "RemoteStash: %s on.", feature);
    else Log(Level::Error, "RemoteStash: %s off: %s.", feature, reason);
    return reason == nullptr;
}

auto __cdecl Status(D2R::Game::Client*, const D2RL::ConsoleCommandContext* command, void*) noexcept -> D2RL::ConsoleCommandResult {
    const std::string_view args(command->args != nullptr ? command->args : "", command->args != nullptr ? command->argsLength : 0);
    if (args == "toggle") return Toggle(Source::Console) ? D2RL::ConsoleCommandResult::Handled : D2RL::ConsoleCommandResult::Failed;
    if (!args.empty() && args != "status") return D2RL::ConsoleCommandResult::InvalidArguments;
    char line[320];
    std::snprintf(line, sizeof(line),
        "Remote Stash 3.0.0: items=%s gold=%s button=%s shortcut=%s walk=%s hold=%s stash=%s remoteItemChecks=%u remoteGold=%u goldRefused=%u",
        ItemsReady ? "on" : "off", GoldReady ? "on" : "off", ButtonReady ? "on" : "off", ShortcutReady ? "on" : "off", WalkReady ? "on" : "off",
        HoldReady ? "on" : "off",
        IsOpen(ui::StockPanel::Stash) ? "open" : "closed", RemoteItems.load(), RemoteGold.load(), GoldRefused.load());
    command->plugin->WriteConsoleMessage(line);
    Log(Level::Info, "%s", line);
    return D2RL::ConsoleCommandResult::Handled;
}

auto Load() -> bool {
    if (Context->loaderVersionNumber < MinimumLoader) {
        Log(Level::Error, "RemoteStash: D2RLoader 1.4.2 or later is required.");
        return false;
    }
    const auto* build = D2RL::GetBuildName(Context);
    Log(Level::Info, "RemoteStash: D2R build %s; validating native fingerprint.", build != nullptr ? build : "unknown");
    Boot = Parse(LiveDocument());
    LoadModButton(Boot);
    Running.Set(Boot);
    SettingsSchema = LivePage::Schema(!ActiveMpqRoot.empty());
    (void)SettingsMenu.Start(Context, SettingsSchema.c_str(), GetSetting, SetSetting, nullptr);
    if (!Boot.enabled) {
        Log(Level::Info, "RemoteStash: disabled in its TOML; nothing is hooked.");
        return true;
    }
    if (!Query(Panels, D2RL::PanelServiceCloseStockPanelFieldEnd) || !Query(Network, D2RL::NetworkServiceWrapClientCommandSetFieldEnd)) {
        Log(Level::Error, "RemoteStash: the panel or network service is missing.");
        return false;
    }
    const ui::UiStateListener listener{.structSize = ui::UiStateListenerSize, .callback = OnUiState};
    ui::UiStateListenerHandle listening{};
    if (Panels->registerUiStateListener(Context, &listener, &listening) != ui::Result::Success) {
        Log(Level::Error, "RemoteStash: the panel listener was refused.");
        return false;
    }
    ItemsReady = Report("items", StartItems());
    // A stash that opens and then loses what is dropped in it on screen is worse than none
    if (!ItemsReady) return false;
    GoldReady = Report("gold", StartGold());
    // From here on the game code is changed, so the load no longer fails
    WalkReady = Report("walking with the stash open", StartWalk());
    HoldReady = Report("walking on while the stash opens", StartHold());
    const char* button = "an embedded resource is missing";
    try {
        button = StartButton();
    } catch (...) {
    }
    ButtonReady = Report("inventory button", button);
    ShortcutReady = Report("shortcut", StartShortcut());
    (void)Context->RegisterConsoleCommand("remote-stash", Status, "Remote Stash: status | toggle");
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
        Log(Level::Error, "RemoteStash: not loaded: %s.", reason.what());
    } catch (...) {
        Log(Level::Error, "RemoteStash: not loaded.");
    }
    SettingsMenu.Stop();
    return false;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
    SettingsMenu.Stop();
}
