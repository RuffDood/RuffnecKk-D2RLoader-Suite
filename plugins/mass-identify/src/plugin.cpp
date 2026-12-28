// MassID 2.2.6: Shift + right click on a Tome of Identify identifies the chosen containers. Everything runs on PluginSDK 0.6.0
// services except D2R's own identify function: ItemService's edit only sets the flag, so the item stays out of the Chronicle
// (D2RLoader/D2RLoader#264).
#include "policy.hpp"

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/input.h>
#include <D2RLPlugin/inventory.h>
#include <D2RLPlugin/item.h>
#include <D2RLPlugin/localization.h>
#include <D2RLPlugin/network.h>
#include <D2RLPlugin/shared_events.h>
#include <D2RLPlugin/stats.h>
#include <D2RLPlugin/units.h>
#include <D2RLPlugin/widgets.h>

#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace RuffnecKk::MassIdentify {
namespace {

namespace Items = D2RL::Items;
namespace Inventory = D2RL::Inventory;
namespace Input = D2RL::Input;
namespace Network = D2RL::Network;
namespace Events = D2RL::SharedEvents;
namespace Units = D2RL::Units;
using Items::ItemContainer;

constexpr std::uintptr_t IdentifyItemRva = 0x46E8C0;
constexpr std::array<std::uint8_t, 32> IdentifyItemExpected{
    0x48, 0x89, 0x6C, 0x24, 0x20, 0x41, 0x54, 0x41,
    0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x50, 0x49,
    0x8B, 0xE8, 0x45, 0x0F, 0xB6, 0xE1, 0x4C, 0x8B,
    0xF2, 0x4C, 0x8D, 0x0D, 0x30, 0xD7, 0x8A, 0x01,
};
using IdentifyItemFn = void(__fastcall*)(void* game, void* actor, void* item, std::uint8_t) noexcept;

struct TooltipLocale {
    std::string_view defenseFingerprint;
    std::string_view massIdentifyText;
};
constexpr std::array TooltipLocales{
    TooltipLocale{"Defense: %d", "Shift + Right Click to Mass ID"},
    TooltipLocale{"防禦：%d", "Shift + 右鍵點擊以批量鑑定"},
    TooltipLocale{"Verteidigung: %d", "Umschalt + Rechtsklick für Massenidentifizierung"},
    TooltipLocale{"Defensa: %d", "Mayús + clic derecho para identificar todo"},
    TooltipLocale{"Défense : %d", "Maj + clic droit pour tout identifier"},
    TooltipLocale{"Difesa: %d", "Maiusc + clic destro per identificare tutto"},
    TooltipLocale{"방어력: %d", "Shift + 오른쪽 클릭으로 모두 감정"},
    TooltipLocale{"Obrona: %d", "Shift + prawy przycisk, aby zidentyfikować wszystko"},
    TooltipLocale{"防御力: %d", "Shift + 右クリックですべて鑑定"},
    TooltipLocale{"Defesa: %d", "Shift + clique direito para identificar tudo"},
    TooltipLocale{"Защита: %d", "Shift + ПКМ, чтобы опознать всё"},
    TooltipLocale{"防御: %d", "Shift + 右键点击以批量辨识"},
};

const D2RL::PluginContext* Context{};
Config Settings{};
IdentifyItemFn IdentifyItem{};
const D2RL::InputService* InputService{};
const D2RL::InventoryService* InventoryService{};
const D2RL::ItemService* ItemService{};
const D2RL::LocalizationService* LocalizationService{};
const D2RL::NetworkService* NetworkService{};
const D2RL::SharedEventService* EventService{};
const D2RL::StatService* StatService{};
const D2RL::UnitService* UnitService{};
const D2RL::WidgetService* WidgetService{};
Input::ListenerHandle InputListener{};
Events::ListenerHandle TooltipListener{};
Network::ClientCommandWrapperHandle IdentifyWrapper{};

std::atomic<std::uint32_t> RequestsSent{}, RequestsAccepted{}, RequestsRejected{}, ItemsIdentified{}, ChargesConsumed{}, DiagnosticMessages{};

enum class Level { Info, Warn, Error };
void Log(Level level, const char* format, ...) noexcept {
    char message[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if (level == Level::Info) Context->LogInfo(message);
    else if (level == Level::Warn) Context->LogWarn(message);
    else Context->LogError(message);
}

auto ShouldLogDiagnostic() noexcept -> bool {
    if (!Settings.diagnosticsEnabled) return false;
    const auto ordinal = ++DiagnosticMessages;
    return ordinal <= 8 || ordinal % 100 == 0;
}

auto IsTomeContainer(ItemContainer container) noexcept -> bool {
    return container == ItemContainer::Inventory || container == ItemContainer::Cube;
}

auto IsIdentified(const Items::ItemInfo& item) noexcept -> bool {
    return (item.stateFlags & Items::ItemStateIdentified) != 0;
}

// ---- client: the click and the tooltip line ----

auto CursorIsEmpty() noexcept -> bool {
    D2RL::PlayerHandle player{};
    D2RL::ItemHandle held{};
    return InventoryService->getLocalPlayer(Context, &player) == Inventory::Result::Success
        && InventoryService->getCursorItem(Context, player, &held) == Inventory::Result::NotFound;
}

// First stage: D2R does not see a click that this consumes, so the Tome never arms its targeting cursor.
auto __cdecl OnMouseButton(const D2RL::PluginContext*, Input::InputEvent* event, void*) noexcept -> Input::InputEventResult {
    constexpr auto ShiftKeys = static_cast<std::uint32_t>(Input::ModifierState::LeftShift)
        | static_cast<std::uint32_t>(Input::ModifierState::RightShift);
    if (event->kind != Input::InputEventKind::Down
        || event->code != static_cast<std::uint32_t>(Input::MouseButton::Right)
        || (event->modifiers & ShiftKeys) == 0 || (event->modifiers & ~ShiftKeys) != 0) {
        return Input::InputEventResult::Native;
    }
    D2RL::Widgets::UiFocus focus{.structSize = D2RL::Widgets::UiFocusSize};
    Items::ItemInfo item{.structSize = Items::ItemInfoSize};
    if (WidgetService->getUiFocus(Context, &focus) != D2RL::Widgets::Result::Success
        || (focus.hovered.flags & D2RL::Widgets::FocusItemSlot) == 0
        || focus.hovered.item == D2RL::InvalidUnitHandle
        || ItemService->getItemInfoForUnit(Context, focus.hovered.item, &item) != Items::Result::Success
        || !ShouldCaptureGesture(Settings.enabled, true, true, CursorIsEmpty(), item.code, IsTomeContainer(item.container))) {
        return Input::InputEventResult::Native;
    }
    const auto packet = MakeRequest(item.runtimeId, RequestsSent + 1);
    const auto result = NetworkService->sendClientCommand(Context, packet.data(), static_cast<std::uint32_t>(packet.size()));
    if (result != Network::Result::Success) {
        Log(Level::Warn, "MassID: the request for Tome %u was not sent (%u).", item.runtimeId, static_cast<unsigned>(result));
        return Input::InputEventResult::Consume;
    }
    ++RequestsSent;
    if (ShouldLogDiagnostic()) Log(Level::Info, "MassID: Shift + right click on Tome %u sent.", item.runtimeId);
    return Input::InputEventResult::Consume;
}

auto TooltipText() noexcept -> std::string_view {
    char defense[128]{};
    if (LocalizationService->getStringByKey(Context, "d2r:ItemStats1h", defense, sizeof(defense), nullptr)
        == D2RL::Localization::Result::Success) {
        for (const auto& locale : TooltipLocales) {
            if (locale.defenseFingerprint == defense) return locale.massIdentifyText;
        }
    }
    return TooltipLocales.front().massIdentifyText;
}

void __cdecl OnTooltip(const D2RL::PluginContext*, Events::ItemTooltipEvent* event, void*) noexcept {
    Items::ItemInfo item{.structSize = Items::ItemInfoSize};
    if (event == nullptr || event->text == nullptr
        || ItemService->getItemInfo(Context, event->item, &item) != Items::Result::Success
        || item.code != IdentifyTomeCode || !IsTomeContainer(item.container)) {
        return;
    }
    const auto text = TooltipText();
    if (text.size() + 1 > event->capacity) return;
    std::memcpy(event->text, text.data(), text.size());
    event->text[text.size()] = '\0';
    event->length = static_cast<std::uint32_t>(text.size());
}

// ---- host: identify and charge ----

struct Target {
    D2RL::UnitHandle item;
    D2RL::UnitHandle owner;
    ItemContainer container;
};

struct Search {
    std::uint32_t tomeId;
    Items::ItemInfo tome{};
    std::vector<Target> targets{};
};

// Unidentified items in the order inventory, Cube, personal stash, shared stash. Listed first: identifying changes the items.
auto CollectTargets(D2RL::PlayerHandle player, Search& search) -> bool {
    const auto visit = [](const D2RL::PluginContext*, const Items::ItemInfo* item, void* user) noexcept {
        auto& found = *static_cast<Search*>(user);
        if (!IsIdentified(*item)) {
            try {
                found.targets.push_back({item->unit, item->owner, item->container});
            } catch (...) {
                return Inventory::IterationAction::Stop;
            }
        }
        return Inventory::IterationAction::Continue;
    };
    constexpr std::array Order{
        std::pair{TargetContainer::Inventory, ItemContainer::Inventory},
        std::pair{TargetContainer::Cube, ItemContainer::Cube},
        std::pair{TargetContainer::PersonalStash, ItemContainer::PersonalStash},
        std::pair{TargetContainer::SharedStash, ItemContainer::SharedStash},
    };
    for (const auto& [target, container] : Order) {
        if (!IncludesTarget(Settings.targets, target)) continue;
        const Inventory::ItemFilter filter{.structSize = Inventory::ItemFilterSize, .containerMask = Items::ContainerBit(container)};
        const auto result = InventoryService->forEachInventoryItem(Context, player, &filter, visit, &search);
        if (result != Inventory::Result::Success) {
            Log(Level::Warn, "MassID: container %u could not be listed (%u).", static_cast<unsigned>(container), static_cast<unsigned>(result));
            if (target == TargetContainer::Inventory) return false;
        }
    }
    return true;
}

auto FindTome(D2RL::PlayerHandle player, Search& search) noexcept -> bool {
    const Inventory::ItemFilter filter{.structSize = Inventory::ItemFilterSize,
        .containerMask = Items::ContainerBit(ItemContainer::Inventory) | Items::ContainerBit(ItemContainer::Cube)};
    const auto visit = [](const D2RL::PluginContext*, const Items::ItemInfo* item, void* user) noexcept {
        auto& found = *static_cast<Search*>(user);
        if (item->runtimeId != found.tomeId || item->code != IdentifyTomeCode) return Inventory::IterationAction::Continue;
        found.tome = *item;
        return Inventory::IterationAction::Stop;
    };
    return InventoryService->forEachInventoryItem(Context, player, &filter, visit, &search) == Inventory::Result::Success
        && search.tome.code == IdentifyTomeCode;
}

// D2R's call takes the unit whose inventory holds the item: the player, or for a shared tab the stash's own helper unit. The
// player in its place leaves a ghost item in the client's personal stash, so such an item is left alone.
auto IdentifyOne(D2RL::UnitHandle player, const Target& target) noexcept -> bool {
    if (target.container == ItemContainer::SharedStash && target.owner == player) return false;
    struct Call {
        D2RL::UnitHandle item;
        D2RL::Native::Unit* actor{};
    } call{target.item};
    const auto onItem = [](const D2RL::PluginContext*, D2RL::Native::Game* game, D2RL::Native::Unit* item, void* user) noexcept {
        if (game != nullptr) IdentifyItem(game, static_cast<Call*>(user)->actor, item, 1);
    };
    static constexpr Units::NativeUnitCallback OnItem = onItem;
    const auto onActor = [](const D2RL::PluginContext* context, D2RL::Native::Game*, D2RL::Native::Unit* actor, void* user) noexcept {
        auto& each = *static_cast<Call*>(user);
        each.actor = actor;
        UnitService->withNativeUnit(context, each.item, OnItem, user);
    };
    Items::ItemInfo after{.structSize = Items::ItemInfoSize};
    return UnitService->withNativeUnit(Context, target.owner, onActor, &call) == Units::Result::Success
        && ItemService->getItemInfoForUnit(Context, target.item, &after) == Items::Result::Success && IsIdentified(after);
}

auto Commit(D2RL::PlayerHandle player, const Items::ExistingItemOperation& operation) noexcept -> Items::Result {
    const Items::ExistingItemTransaction transaction{
        .structSize = Items::ExistingItemTransactionSize, .player = player, .operationCount = 1, .operations = &operation};
    Items::ExistingItemTransactionResult result{.structSize = Items::ExistingItemTransactionResultSize};
    return ItemService->executeExistingItemTransaction(Context, &transaction, &result);
}

// A stat write reaches the client only with an item update; the move onto its own cell sends one.
auto SetCharges(D2RL::PlayerHandle player, const Items::ItemInfo& tome, std::int32_t count) noexcept -> bool {
    if (StatService->setStat(Context, tome.unit, QuantityStat, 0, count) != D2RL::Stats::Result::Success) return false;
    Items::ExistingItemOperation operation{.structSize = Items::ExistingItemOperationSize,
        .kind = Items::ExistingItemOperationKind::Move, .item = tome.handle};
    operation.move.destination = {.structSize = Items::ItemDestinationSize, .container = tome.container,
        .placement = Items::Placement::Exact, .x = static_cast<std::uint32_t>(tome.x), .y = static_cast<std::uint32_t>(tome.y)};
    if (const auto result = Commit(player, operation); result != Items::Result::Success) {
        Log(Level::Warn, "MassID: the client shows the Tome's %d charges only after its next move (%u).", count, static_cast<unsigned>(result));
    }
    return true;
}

// A debit must leave a positive count, so emptying the Tome is a stat write.
auto TakeCharges(D2RL::PlayerHandle player, const Items::ItemInfo& tome, std::int32_t count) noexcept -> bool {
    if (count >= tome.quantity) return SetCharges(player, tome, 0);
    Items::ExistingItemOperation operation{.structSize = Items::ExistingItemOperationSize,
        .kind = Items::ExistingItemOperationKind::Debit, .item = tome.handle};
    operation.debit.quantity = static_cast<std::uint32_t>(count);
    return Commit(player, operation) == Items::Result::Success;
}

auto Reject(std::uint32_t tomeId, const char* reason) noexcept -> bool {
    ++RequestsRejected;
    Log(Level::Warn, "MassID: rejected the request for Tome %u (%s).", tomeId, reason);
    return false;
}

auto IdentifyFromTome(D2RL::PlayerHandle player, std::uint32_t tomeId) -> bool {
    Search search{.tomeId = tomeId};
    if (player == D2RL::InvalidPlayerHandle) return Reject(tomeId, "sender not found");
    if (!FindTome(player, search)) return Reject(tomeId, "not an owned Identify Tome");
    if (!CollectTargets(player, search)) return Reject(tomeId, "inventory unreadable");
    const auto budget = IdentificationBudget(Settings.freeIdentification, search.tome.quantity);
    D2RL::UnitHandle playerUnit{};
    if (UnitService->handleFromPlayer(Context, player, &playerUnit) != Units::Result::Success) return Reject(tomeId, "sender has no unit");
    const auto planned = PlannedIdentifications(budget, search.targets.size());
    const bool charged = !Settings.freeIdentification && planned > 0;
    // Paid first, so a Tome that cannot be charged identifies nothing
    if (charged && !TakeCharges(player, search.tome, planned)) return Reject(tomeId, "its charges could not be taken");
    std::int32_t identified{};
    std::uint32_t failed{};
    for (const auto& target : search.targets) {
        if (identified >= planned) break;
        if (IdentifyOne(playerUnit, target)) ++identified;
        else ++failed;
    }
    if (failed != 0) Log(Level::Warn, "MassID: %u items could not be identified and cost nothing.", failed);
    if (charged && identified < planned && !SetCharges(player, search.tome, search.tome.quantity - identified)) {
        Log(Level::Error, "MassID: %d unused charges could not be given back to Tome %u.", planned - identified, tomeId);
    }
    if (charged) ChargesConsumed += static_cast<std::uint32_t>(identified);
    ++RequestsAccepted;
    ItemsIdentified += static_cast<std::uint32_t>(identified);
    if (ShouldLogDiagnostic()) {
        Log(Level::Info, "MassID: Tome %u with %d charges identified %d of %zu items; free=%s.", tomeId, search.tome.quantity,
            identified, search.targets.size(), Settings.freeIdentification ? "true" : "false");
    }
    return true;
}

// Client opcode 0x34 on the host. Cain's own requests go on to D2R; MassID's private one stops here.
auto __cdecl OnIdentifyCommand(const D2RL::PluginContext*, const Network::ClientCommandRequest* request, void*) noexcept
    -> Network::ClientCommandOutcome {
    if (!IsPrivateRequest(request->bytes, static_cast<std::int32_t>(request->size))) return Network::ClientCommandOutcome::PassThrough;
    try {
        return IdentifyFromTome(request->player, ReadU32(request->bytes, 1)) ? Network::ClientCommandOutcome::Done
                                                                            : Network::ClientCommandOutcome::Rejected;
    } catch (...) {
        return Network::ClientCommandOutcome::Rejected;
    }
}

// ---- setup ----

auto ReadConfiguration() noexcept -> bool {
    static std::array<char, 65'536> buffer;
    std::uint32_t requiredSize{};
    if (!Context->ReadConfig(buffer.data(), static_cast<std::uint32_t>(buffer.size()), &requiredSize)) {
        Context->LogError("MassID: the configuration could not be read, or exceeds 65535 bytes.");
        return false;
    }
    try {
        std::string error;
        if (ParseConfig(std::string_view(buffer.data()), Settings, error)) return true;
        Log(Level::Error, "MassID: invalid TOML (%s); nothing was registered.", error.c_str());
    } catch (...) {
    }
    return false;
}

template <class T>
auto Query(const T*& service, bool (*complete)(const T*) noexcept, const char* name) noexcept -> bool {
    if (Context->QueryService(&service) == D2RL::ServiceQueryResult::Success && complete(service)) return true;
    Log(Level::Error, "MassID: %s is missing or too old. MassID needs D2RLoader 1.4.2 or later.", name);
    return false;
}

auto QueryServices() noexcept -> bool {
    return Query<D2RL::InputService>(InputService, [](const auto* s) noexcept { return D2RL::HasInputServiceField(s, D2RL::InputServiceRegisterInputListenerFieldEnd); }, "InputService")
        && Query<D2RL::InventoryService>(InventoryService, [](const auto* s) noexcept { return D2RL::HasInventoryServiceField(s, D2RL::InventoryServiceRequiredSize); }, "InventoryService")
        && Query<D2RL::ItemService>(ItemService, [](const auto* s) noexcept { return D2RL::HasItemServiceField(s, D2RL::ItemServiceUnitReadsFieldEnd); }, "ItemService")
        && Query<D2RL::LocalizationService>(LocalizationService, [](const auto* s) noexcept { return D2RL::HasLocalizationServiceField(s, D2RL::LocalizationServiceRequiredSize); }, "LocalizationService")
        && Query<D2RL::NetworkService>(NetworkService, [](const auto* s) noexcept { return D2RL::HasNetworkServiceField(s, D2RL::NetworkServiceSendClientCommandFieldEnd); }, "NetworkService")
        && Query<D2RL::SharedEventService>(EventService, [](const auto* s) noexcept { return D2RL::HasSharedEventServiceField(s, D2RL::SharedEventServiceItemTooltipEditFieldEnd); }, "SharedEventService")
        && Query<D2RL::StatService>(StatService, [](const auto* s) noexcept { return D2RL::HasStatServiceField(s, D2RL::StatServiceSetStatFieldEnd); }, "StatService")
        && Query<D2RL::UnitService>(UnitService, [](const auto* s) noexcept { return D2RL::HasUnitServiceField(s, D2RL::UnitServiceWithNativeUnitFieldEnd); }, "UnitService")
        && Query<D2RL::WidgetService>(WidgetService, [](const auto* s) noexcept { return D2RL::HasWidgetServiceField(s, D2RL::WidgetServiceGetUiFocusFieldEnd); }, "WidgetService");
}

void Unregister() noexcept {
    if (Context == nullptr) return;
    if (InputListener != 0) InputService->unregisterListener(Context, InputListener);
    if (TooltipListener != Events::InvalidHandle) EventService->unregisterItemTooltipListener(Context, TooltipListener);
    if (IdentifyWrapper != Network::InvalidClientCommandWrapperHandle) NetworkService->unwrapClientCommand(Context, IdentifyWrapper);
    InputListener = {};
    TooltipListener = Events::InvalidHandle;
    IdentifyWrapper = Network::InvalidClientCommandWrapperHandle;
}

auto Register() noexcept -> bool {
    const Network::ClientCommandWrapperRegistration wrapper{.structSize = Network::ClientCommandWrapperRegistrationSize,
        .opcode = CainIdentifyOpcode, .callback = OnIdentifyCommand};
    const Events::ItemTooltipListener tooltip{.structSize = Events::ItemTooltipListenerSize, .slot = 100,
        .region = Events::ItemTooltipRegion::ActionFooter, .position = Events::ItemTooltipPosition::Bottom, .callback = OnTooltip};
    const Input::InputListenerRegistration click{.structSize = Input::InputListenerRegistrationSize, .priority = 100,
        .stage = Input::InputStage::First, .devices = static_cast<std::uint32_t>(Input::InputDeviceMask::Mouse),
        .events = static_cast<std::uint32_t>(Input::InputEventMask::MouseButton), .callback = OnMouseButton};
    const char* failed = nullptr;
    if (NetworkService->wrapClientCommand(Context, &wrapper, &IdentifyWrapper) != Network::Result::Success) failed = "identify command wrapper";
    else if (EventService->registerItemTooltipListener(Context, &tooltip, &TooltipListener) != Events::Result::Success) failed = "tooltip listener";
    else if (InputService->registerInputListener(Context, &click, &InputListener) != Input::Result::Success) failed = "mouse listener";
    if (failed == nullptr) return true;
    Log(Level::Error, "MassID: the %s could not be registered.", failed);
    Unregister();
    return false;
}

auto __cdecl Status(D2R::Game::Client*, const D2RL::ConsoleCommandContext* command, void*) noexcept -> D2RL::ConsoleCommandResult {
    if (command == nullptr || command->plugin == nullptr) return D2RL::ConsoleCommandResult::Failed;
    char message[512];
    std::snprintf(message, sizeof(message),
        "MassID 2.2.6: enabled=%d; freeIdentification=%d; includeCube=%d; includePersonalStash=%d; includeSharedStash=%d; "
        "diagnostics=%d; sent=%u; accepted=%u; rejected=%u; identified=%u; consumed=%u.",
        Settings.enabled, Settings.freeIdentification, Settings.targets.includeCube, Settings.targets.includePersonalStash,
        Settings.targets.includeSharedStash, Settings.diagnosticsEnabled, RequestsSent.load(), RequestsAccepted.load(),
        RequestsRejected.load(), ItemsIdentified.load(), ChargesConsumed.load());
    command->plugin->WriteConsoleMessage(message);
    return D2RL::ConsoleCommandResult::Handled;
}

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-mass-identify",
    .name = "MassID",
    .version = "2.2.6",
    .author = "RuffnecKk",
    .description = "Identifies selected item containers from an Identify Tome.",
    .flags = D2RL::PluginFlags::Shared,
};

} // namespace

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* { return &Info; }

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
    if (!D2RL::HasContext(context) || context->abiVersion != D2RL_PLUGIN_ABI_VERSION) return false;
    Context = context;
    Settings = {};
    if (!ReadConfiguration()) return false;
    if (Settings.enabled) {
        if (!QueryServices()) return false;
        const char* const build = D2RL::GetBuildName(context);
        Log(Level::Info, "MassID: D2R build %s; validating native fingerprint.", build != nullptr ? build : "unknown");
        if (context->exeBase == 0
            || !context->CheckExpectedBytes(IdentifyItemRva, IdentifyItemExpected.data(), static_cast<std::uint32_t>(IdentifyItemExpected.size()))) {
            context->LogError("MassID: D2R's identify function is not the expected one; nothing was registered.");
            return false;
        }
        IdentifyItem = reinterpret_cast<IdentifyItemFn>(context->exeBase + IdentifyItemRva);
        if (!Register()) return false;
    }
    if (!context->RegisterConsoleCommand("mass-id", Status, "Show MassID settings and counters.")) {
        context->LogWarn("MassID: the status command could not be registered.");
    }
    Log(Level::Info, "MassID 2.2.6 by RuffnecKk loaded: enabled=%d; cube=%d; personal stash=%d; shared stash=%d; free=%d; no hooks.",
        Settings.enabled, Settings.targets.includeCube, Settings.targets.includePersonalStash, Settings.targets.includeSharedStash,
        Settings.freeIdentification);
    return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
    Unregister();
    Context = nullptr;
}

} // namespace RuffnecKk::MassIdentify
