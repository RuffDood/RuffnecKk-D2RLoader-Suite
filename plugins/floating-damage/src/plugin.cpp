#include <D2RLPlugin/api.h>

// The player-facing feature design originates from Fr4nsson's D2R Damage
// Numbers project (MIT). The SDK lifecycle, combat and frame listeners are
// RuffnecKk adaptations around D2RHUD-derived presentation code. locbones
// authorized that code's use, modification, and redistribution on 2026-08-16.

#include "config_parser.hpp"
#include "default_config.hpp"
#include "floating_damage.hpp"
#include "guest_channel.hpp"
#include "running_total.hpp"
#include "hp_loss.hpp"
#include "target_points.hpp"
#include "text_painter.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {
using FloatingDamage::Guests::LossSource;

constexpr std::uint32_t MonsterUnitType = 1;

const D2RL::PluginContext* Context{};
const D2RL::LifecycleService* LifecycleService{};
const D2RL::InputService* InputService{};
const D2RL::CombatService* CombatService{};
const D2RL::UnitService* UnitService{};
const D2RL::OverlayService* OverlayService{};
D2RL::Overlay::ListenerHandle FrameListener{
    D2RL::Overlay::InvalidListenerHandle};
FloatingDamage::FontCache Fonts;
FloatingDamage::TargetPoints Targets;
// Seconds of drawing, on the UI thread.
double FrameClock{};
std::atomic_bool RetryFonts{};
std::array<D2RL::Combat::ListenerHandle, 4> CombatListeners{};
D2RL::Input::ActionHandle ToggleAction{D2RL::Input::InvalidHandle};
D2RL::Lifecycle::ListenerHandle GameJoinedListener{
    D2RL::Lifecycle::InvalidHandle};
D2RL::Lifecycle::ListenerHandle GameLeftListener{
    D2RL::Lifecycle::InvalidHandle};
D2RL::Lifecycle::ListenerHandle LocalPlayerReadyListener{
    D2RL::Lifecycle::InvalidHandle};
std::atomic<std::uint64_t> CapturedEvents{};
std::atomic<std::uint64_t> DirectCapturedEvents{};
std::atomic<std::uint64_t> PeriodicCapturedEvents{};
std::atomic<std::uint64_t> DisplayedEvents{};
std::atomic<std::uint64_t> TopPoints{};
std::atomic<std::uint64_t> OriginPoints{};
std::atomic<std::uint64_t> HeldPoints{};
std::atomic<std::uint64_t> ProjectionFailures{};
std::atomic<std::uint64_t> DrawnFrames{};
std::atomic_bool RuntimeActive{};
std::atomic<std::uint64_t> UnitInfoFailures{};
// Hits whose lifeBefore -> lifeAfter shows another number than the popup.
std::atomic<std::uint64_t> HitLifeDifferences{};
std::atomic_bool BlowCheckLogged{};
std::atomic<std::int32_t> LastLossBefore{};
std::atomic<std::int32_t> LastLossAfter{};
std::atomic<std::uint64_t> CrushingBlowCapturedEvents{};
// Direct hits that went into a running total.
std::atomic<std::uint64_t> RapidCapturedEvents{};
std::atomic<std::uint64_t> CapturedLife{};
std::atomic<std::int32_t> LastBlowBefore{};
std::atomic<std::int32_t> LastBlowAfter{};
std::atomic_bool DirectCheckLogged{};
std::atomic_bool PeriodicCheckLogged{};
// The shipped default TOML with the active mod's show_dps_counter default.
std::string ModDefaultConfigToml;
D2RL::Config::ListenerHandle ConfigListener{D2RL::Config::InvalidHandle};
// The config file as last read. UI thread only, like the settings.
std::optional<std::string> LastConfigText;

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-floating-damage",
    .name = "Floating Damage",
    .version = "2.0.0+v142.1",
    .author = "RuffnecKk",
    .description = "Shows floating combat numbers and rolling damage per second.",
    .flags = D2RL::PluginFlags::Client,
};

std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

// Replaces a never-edited shipped TOML with the active mod's default. The
// loader writes the embedded shipped TOML before the plugin starts, so
// EnsureConfig alone never reaches a fresh file.
bool ApplyModDefaultToShippedConfig(
        std::string_view activeMod,
        bool& applied) noexcept {
    applied = false;
    constexpr std::size_t MaximumConfigBytes = 65'536;
    std::array<char, MaximumConfigBytes> buffer{};
    std::uint32_t required{};
    if (!Context->ReadConfig(
            buffer.data(),
            static_cast<std::uint32_t>(buffer.size()),
            &required)) {
        return false;
    }
    if (!FloatingDamage::ShouldApplyModDefault(
            std::string_view(buffer.data()),
            RuffnecKk::FloatingDamage::DefaultConfigToml,
            activeMod)) {
        return true;
    }
    if (!Context->WriteConfig(ModDefaultConfigToml.c_str())) return false;
    applied = true;
    return true;
}

enum class ConfigLoad { Start, Command, FileChange };

bool LoadConfig(ConfigLoad load) {
    const char* kept = load == ConfigLoad::Start
        ? "nothing was installed" : "the settings in use stay";
    constexpr std::size_t MaximumConfigBytes = 65'536;
    std::array<char, MaximumConfigBytes> buffer{};
    std::uint32_t required{};
    if (!Context->ReadConfig(
            buffer.data(),
            static_cast<std::uint32_t>(buffer.size()),
            &required)) {
        D2RL::LogErrorF(
            Context,
            "FloatingDamage: configuration %s; %s.",
            required >= buffer.size()
                ? "exceeds 65535 bytes" : "could not be read",
            kept);
        return false;
    }

    if (load != ConfigLoad::FileChange) LastConfigText.reset();
    FloatingDamage::Config config = FloatingDamage::GetConfig();
    const bool wasEnabled = config.enabled;
    std::string error;
    switch (FloatingDamage::ReadConfigText(
            buffer.data(), LastConfigText, config, error)) {
    case FloatingDamage::ConfigText::Unchanged:
        return false;
    case FloatingDamage::ConfigText::Invalid:
        D2RL::LogErrorF(
            Context,
            "FloatingDamage: invalid TOML (%s); %s.",
            error.c_str(),
            kept);
        return false;
    case FloatingDamage::ConfigText::Applied:
        break;
    }

    FloatingDamage::SetConfig(config);
    // Saving another setting must not undo the toggle key.
    if (load != ConfigLoad::FileChange || config.enabled != wasEnabled)
        FloatingDamage::SetEnabled(config.enabled);
    RetryFonts.store(true, std::memory_order_release);
    return true;
}

// On the UI thread, after any save of the config file. A save by this plugin
// is read too: it can hold an edit that the player made just before.
void __cdecl OnConfigChanged(
        const D2RL::PluginContext*,
        const D2RL::Config::ConfigChangedEvent* event,
        void*) noexcept {
    if (!event || event->structSize < D2RL::Config::ConfigChangedEventSize
            || !LoadConfig(ConfigLoad::FileChange)
            || event->cause == D2RL::Config::ConfigChangedCause::Write)
        return;
    const char* message = FloatingDamage::GetConfig().enabled
            && !RuntimeActive.load(std::memory_order_acquire)
        ? "Floating Damage: saved settings read; restart D2R to install it."
        : "Floating Damage: saved settings applied.";
    Context->LogInfo(message);
    Context->WriteConsoleMessage(message);
}

void RegisterConfigListener() noexcept {
    const D2RL::Config::ConfigChangedListener listener{
        .structSize = D2RL::Config::ConfigChangedListenerSize,
        .callback = OnConfigChanged,
    };
    const auto* api = Context->GetApi();
    if (D2RL::HasPluginApiField(
            api, D2RL::PluginApiUnregisterConfigChangedListenerFieldEnd)
            && api->registerConfigChangedListener(
                Context, &listener, &ConfigListener)
                == D2RL::Config::Result::Success)
        return;
    ConfigListener = D2RL::Config::InvalidHandle;
    Context->LogWarn(
        "FloatingDamage: saved settings need 'floating-damage reload': the loader does not report changes to the file.");
}

void UnregisterConfigListener() noexcept {
    if (Context && ConfigListener != D2RL::Config::InvalidHandle)
        (void)Context->GetApi()->unregisterConfigChangedListener(
            Context, ConfigListener);
    ConfigListener = D2RL::Config::InvalidHandle;
}

auto __cdecl OnToggleInputAction(
    const D2RL::PluginContext*,
    const D2RL::Input::ActionEvent* event,
    void*
) noexcept -> D2RL::Input::ActionResult {
    if (D2RL::Input::HasActionEventField(
            event, D2RL::Input::ActionEventRequiredSize)
            && event->kind == D2RL::Input::ActionEventKind::Pressed) {
        FloatingDamage::RequestToggle();
    }
    return D2RL::Input::ActionResult::Ignored;
}

void UnregisterInputAction() noexcept {
    if (InputService && Context
            && ToggleAction != D2RL::Input::InvalidHandle) {
        (void)InputService->unregisterAction(Context, ToggleAction);
    }
    ToggleAction = D2RL::Input::InvalidHandle;
    InputService = nullptr;
}

bool RegisterInputAction() noexcept {
    if (Context->QueryService(
            &InputService) != D2RL::ServiceQueryResult::Success
            || !D2RL::HasInputServiceField(
                InputService, D2RL::InputServiceRequiredSize)
            || InputService->registerAction == nullptr
            || InputService->unregisterAction == nullptr) {
        Context->LogError(
            "FloatingDamage: D2RLoader Input service v1 is unavailable.");
        InputService = nullptr;
        return false;
    }

    const D2RL::Input::ActionRegistration registration{
        .structSize = D2RL::Input::ActionRegistrationSize,
        .flags = 0,
        .logicalId = "toggle-floating-damage",
        .displayName = "Toggle Floating Damage",
        .category = "RuffnecKk Suite",
        .defaultPrimary = {
            D2RL::Input::Key::Z,
            D2RL::Input::Modifier::Shift,
        },
        .defaultSecondary = {
            D2RL::Input::Key::None,
            D2RL::Input::Modifier::None,
        },
        .callback = OnToggleInputAction,
        .userData = nullptr,
    };
    const auto result = InputService->registerAction(
        Context, &registration, &ToggleAction);
    if (result == D2RL::Input::Result::Success
            && ToggleAction != D2RL::Input::InvalidHandle) {
        return true;
    }

    D2RL::LogErrorF(
        Context,
        "FloatingDamage: Input v1 action registration failed with result %u.",
        static_cast<unsigned>(result));
    ToggleAction = D2RL::Input::InvalidHandle;
    InputService = nullptr;
    return false;
}

void __cdecl OnGameplayLifecycle(
    const D2RL::PluginContext*,
    const D2RL::Lifecycle::GameplayEvent* event,
    void*) noexcept {
    if (!D2RL::Lifecycle::HasGameplayEventField(
            event, D2RL::Lifecycle::GameplayEventRequiredSize)) {
        return;
    }

    switch (event->kind) {
    case D2RL::Lifecycle::GameplayEventKind::GameJoined:
    case D2RL::Lifecycle::GameplayEventKind::GameLeft:
        FloatingDamage::SetGameplayActive(false);
        FloatingDamage::Guests::Reset();
        break;
    case D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady:
        FloatingDamage::SetGameplayActive(true);
        break;
    default:
        break;
    }
}

void UnregisterLifecycleListeners() noexcept {
    const auto unregister = [](D2RL::Lifecycle::ListenerHandle& handle) {
        if (LifecycleService && Context
                && handle != D2RL::Lifecycle::InvalidHandle) {
            (void)LifecycleService->unregisterGameplayEventListener(
                Context, handle);
        }
        handle = D2RL::Lifecycle::InvalidHandle;
    };
    unregister(LocalPlayerReadyListener);
    unregister(GameLeftListener);
    unregister(GameJoinedListener);
}

bool RegisterLifecycleListener(
    D2RL::Lifecycle::GameplayEventKind kind,
    D2RL::Lifecycle::ListenerHandle& handle,
    const char* failureMessage) noexcept {
    const D2RL::Lifecycle::GameplayEventListener listener{
        .structSize = D2RL::Lifecycle::GameplayEventListenerSize,
        .flags = 0,
        .kind = kind,
        .reserved = 0,
        .callback = OnGameplayLifecycle,
        .userData = nullptr,
    };
    const auto result = LifecycleService->registerGameplayEventListener(
        Context, &listener, &handle);
    if (result == D2RL::Lifecycle::Result::Success
            && handle != D2RL::Lifecycle::InvalidHandle) {
        return true;
    }
    if (handle != D2RL::Lifecycle::InvalidHandle) {
        (void)LifecycleService->unregisterGameplayEventListener(
            Context, handle);
    }
    if (Context) Context->LogError(failureMessage);
    handle = D2RL::Lifecycle::InvalidHandle;
    return false;
}

bool RegisterLifecycleListeners() noexcept {
    if (Context->QueryService(
            &LifecycleService) != D2RL::ServiceQueryResult::Success
            || !D2RL::HasLifecycleServiceField(
                LifecycleService,
                D2RL::LifecycleServiceRequiredSize)
            || LifecycleService->registerGameplayEventListener == nullptr
            || LifecycleService->unregisterGameplayEventListener == nullptr) {
        Context->LogError(
            "FloatingDamage: D2RLoader Lifecycle service v1 is unavailable.");
        LifecycleService = nullptr;
        return false;
    }

    if (!RegisterLifecycleListener(
            D2RL::Lifecycle::GameplayEventKind::GameJoined,
            GameJoinedListener,
            "FloatingDamage: GameJoined listener registration failed.")) {
        LifecycleService = nullptr;
        return false;
    }
    if (!RegisterLifecycleListener(
            D2RL::Lifecycle::GameplayEventKind::GameLeft,
            GameLeftListener,
            "FloatingDamage: GameLeft listener registration failed.")) {
        UnregisterLifecycleListeners();
        LifecycleService = nullptr;
        return false;
    }
    if (!RegisterLifecycleListener(
            D2RL::Lifecycle::GameplayEventKind::LocalPlayerReady,
            LocalPlayerReadyListener,
            "FloatingDamage: LocalPlayerReady listener registration failed.")) {
        UnregisterLifecycleListeners();
        LifecycleService = nullptr;
        return false;
    }
    return true;
}

bool SaveEnabled(bool enabled) noexcept {
    const auto* api = Context->GetApi();
    if (!D2RL::HasPluginApiField(
            api, D2RL::PluginApiWriteConfigValueFieldEnd)) {
        Context->LogError(
            "FloatingDamage: general.enabled was not saved: the loader cannot write one setting.");
        return false;
    }
    D2RL::Config::Value value{};
    value.structSize = D2RL::Config::ValueSize;
    value.boolean = enabled ? 1u : 0u;
    const auto result = api->writeConfigValue(
        Context, "general.enabled", D2RL::Config::ValueType::Bool, &value);
    if (result == D2RL::Config::Result::Success) return true;
    D2RL::LogErrorF(
        Context,
        "FloatingDamage: general.enabled was not saved (result %u).",
        static_cast<unsigned>(result));
    return false;
}

// The client's copy of the monster, at the point where the game puts text
// above it. Runs in the frame listener, on the UI thread.
bool TryProjectTargetToScreen(
    std::uint32_t unitType,
    std::uint32_t unitId,
    FloatingDamage::TargetPlace& place) noexcept {
    using Source = FloatingDamage::TargetPoints::Source;
    const auto identity = D2RL::Units::Identity(
        static_cast<D2RL::Lifecycle::UnitType>(unitType), unitId);
    D2RL::UnitHandle unit{D2RL::InvalidUnitHandle};
    const bool found = UnitService->handleFromIdentity(
        Context, &identity, &unit) == D2RL::Units::Result::Success;
    D2RL::Overlay::Point point{};
    const Source source = Targets.Place(
        unitId,
        [&](auto anchor, D2RL::Overlay::Point* at, bool* visible) noexcept {
            return found
                ? OverlayService->unitToScreen(
                    Context, unit, anchor, at, visible)
                : D2RL::Overlay::Result::NotFound;
        },
        point);
    auto& count = source == Source::Top ? TopPoints
        : source == Source::Origin ? OriginPoints
        : source == Source::Held ? HeldPoints
        : ProjectionFailures;
    count.fetch_add(1, std::memory_order_relaxed);
    if (source == Source::None) return false;
    place = {point.x, point.y, Targets.Height(unitId), source == Source::Held};
    return true;
}

auto __cdecl OnFrame(
    const D2RL::PluginContext*,
    const D2RL::Overlay::Frame* frame,
    void*) noexcept -> D2RL::Overlay::FrameResult {
    FrameClock += std::max(frame->deltaTimeSeconds, 0.0f);
    Targets.BeginFrame(FrameClock, frame->screenHeight);
    if (RetryFonts.exchange(false, std::memory_order_acq_rel))
        Fonts.RetryMissing();
    FloatingDamage::Guests::DrawReceived();
    FloatingDamage::Update(std::clamp(frame->deltaTimeSeconds, 0.0f, 0.1f));
    if (!FloatingDamage::IsGameplayActive() || !FloatingDamage::IsEnabled())
        return D2RL::Overlay::FrameResult::Nothing;
    const FloatingDamage::TextPainter painter{
        Context,
        OverlayService,
        frame->canvas,
        Fonts,
        FloatingDamage::GetConfig().fontIndex,
        FrameClock,
    };
    FloatingDamage::Render(painter, frame->screenWidth, frame->screenHeight);
    DrawnFrames.fetch_add(1, std::memory_order_relaxed);
    return D2RL::Overlay::FrameResult::Drawn;
}

void StopDrawing() noexcept {
    if (FrameListener != D2RL::Overlay::InvalidListenerHandle)
        (void)OverlayService->unregisterListener(Context, FrameListener);
    FrameListener = D2RL::Overlay::InvalidListenerHandle;
    if (OverlayService) Fonts.Clear();
    OverlayService = nullptr;
}

// The event's unit when it is a monster. The handle has no readable ID.
bool TryGetMonsterId(
        D2RL::UnitHandle unit,
        std::uint32_t& unitId) noexcept {
    D2RL::Units::UnitInfo info{};
    info.structSize = D2RL::Units::UnitInfoSize;
    if (UnitService->getUnitInfo(Context, unit, &info)
            != D2RL::Units::Result::Success) {
        UnitInfoFailures.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (info.identity.type != D2RL::Lifecycle::UnitType::Monster) return false;
    unitId = info.identity.id;
    return true;
}

void LogFirstCapture(
        bool periodic,
        std::int32_t beforeFixed,
        std::int32_t afterFixed,
        std::int32_t amount) noexcept {
    auto& logged = periodic ? PeriodicCheckLogged : DirectCheckLogged;
    if (!Context || logged.exchange(true, std::memory_order_acq_rel)) return;
    D2RL::LogInfoF(
        Context,
        "FloatingDamage check: %s HP loss captured; read=CombatService; "
        "fixed=%d->%d; popup=%d; dps_counter=%s.",
        periodic ? "periodic" : "direct",
        beforeFixed,
        afterFixed,
        amount,
        FloatingDamage::ShowsDpsCounter() ? "on" : "off");
}

double SecondsNow() noexcept {
    return std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Game thread only.
FloatingDamage::RapidHits StreamedHits;

void QueueCommittedVisibleLoss(
        std::uint32_t targetId,
        const FloatingDamage::HpLoss::Loss& loss,
        FloatingDamage::Kind kind,
        FloatingDamage::Element element,
        LossSource source) noexcept {
    const auto [beforeFixed, afterFixed, amount] = loss;
    if (amount <= 0) return;

    CapturedEvents.fetch_add(1, std::memory_order_relaxed);
    CapturedLife.fetch_add(
        static_cast<std::uint64_t>(amount), std::memory_order_relaxed);
    const bool blow = source == LossSource::CrushingBlow;
    const bool periodic = source == LossSource::Periodic;
    (blow ? LastBlowBefore : LastLossBefore).store(
        beforeFixed, std::memory_order_relaxed);
    (blow ? LastBlowAfter : LastLossAfter).store(
        afterFixed, std::memory_order_relaxed);
    auto& sourceCounter = blow
        ? CrushingBlowCapturedEvents
        : periodic ? PeriodicCapturedEvents : DirectCapturedEvents;
    const std::uint64_t sourceCaptured = sourceCounter.fetch_add(
        1, std::memory_order_relaxed) + 1;
    if (!blow) LogFirstCapture(periodic, beforeFixed, afterFixed, amount);
    if (sourceCaptured == 1 && Context && !blow
            && FloatingDamage::DiagnosticsEnabled()) {
        D2RL::LogInfoF(
            Context,
            periodic
                ? "FloatingDamage captured its first periodic visible HP loss: fixed=%d->%d; popup=%d."
                : "FloatingDamage captured its first committed visible HP loss: fixed=%d->%d; popup=%d.",
            beforeFixed,
            afterFixed,
            amount);
    }
    // The host decides, so that every player sees the same.
    if (source == LossSource::Direct && kind == FloatingDamage::Kind::Normal
            && StreamedHits.Join(targetId, element, SecondsNow())) {
        source = LossSource::Rapid;
        RapidCapturedEvents.fetch_add(1, std::memory_order_relaxed);
    }
    // Before the switch: it is for this player's screen only.
    FloatingDamage::Guests::Share(targetId, amount, kind, element, source);
    if (!FloatingDamage::IsEnabled()) return;

    FloatingDamage::QueueGameDamage(
        amount,
        MonsterUnitType,
        targetId,
        kind,
        element,
        FloatingDamage::Guests::InTotal(source));
    const std::uint64_t displayed = DisplayedEvents.fetch_add(
        1, std::memory_order_relaxed) + 1;
    if (displayed == 1 && Context
            && FloatingDamage::DiagnosticsEnabled()) {
        Context->LogInfo(
            "FloatingDamage queued its first committed target-monster HP loss.");
    }
}

// The listeners run on the host's game thread, after every other listener
// that can change the hit or the tick.
thread_local FloatingDamage::HpLoss::PendingHits PendingMonsterHits;

// The first blow waits for the hit that carried it: that hit reads the life
// the game really left, which proves the number that the popup showed.
struct BlowCheck {
    std::uint32_t targetId{};
    FloatingDamage::HpLoss::Loss loss{};
};
thread_local BlowCheck PendingBlowCheck;

void LogBlowCheck(
        std::uint32_t targetId,
        const D2RL::Combat::HitResultEvent& hit) noexcept {
    const BlowCheck check = std::exchange(PendingBlowCheck, BlowCheck{});
    if (check.loss.popup <= 0 || check.targetId != targetId || !Context
            || BlowCheckLogged.exchange(true, std::memory_order_acq_rel))
        return;
    D2RL::LogInfoF(
        Context,
        "FloatingDamage check: crushing blow HP loss captured; read=CombatService; "
        "fixed=%d->%d; popup=%d; life_at_hit=%d; hit_popup=%d.",
        check.loss.beforeFixed,
        check.loss.afterFixed,
        check.loss.popup,
        hit.lifeBefore,
        FloatingDamage::HpLoss::LossFromHitResult(hit).popup);
}

void __cdecl OnHit(
        const D2RL::PluginContext*,
        D2RL::Combat::HitEvent* event,
        void*) noexcept {
    if (!event || event->structSize < D2RL::Combat::HitEventSize
            || !FloatingDamage::IsGameplayActive()) return;
    FloatingDamage::HpLoss::PendingHit hit{
        .hitId = event->hit.hitId,
        .element = FloatingDamage::HpLoss::ElementFromHit(event->damage),
    };
    if (TryGetMonsterId(event->hit.target, hit.targetId))
        PendingMonsterHits.Remember(hit);
}

void __cdecl OnHitResult(
        const D2RL::PluginContext*,
        const D2RL::Combat::HitResultEvent* event,
        void*) noexcept {
    if (!event || event->structSize < D2RL::Combat::HitResultEventSize
            || !FloatingDamage::IsGameplayActive()) return;
    FloatingDamage::HpLoss::PendingHit hit{};
    if (!PendingMonsterHits.Take(event->hit.hitId, hit)) return;
    LogBlowCheck(hit.targetId, *event);
    const auto loss = FloatingDamage::HpLoss::LossFromHitResult(*event);
    if (loss.popup != FloatingDamage::HpLoss::VisibleHitpointLoss(
            event->lifeBefore, event->lifeAfter))
        HitLifeDifferences.fetch_add(1, std::memory_order_relaxed);
    QueueCommittedVisibleLoss(
        hit.targetId,
        loss,
        FloatingDamage::HpLoss::KindFromHitFlags(event->hit.flags),
        hit.element,
        LossSource::Direct);
}

// A blow that another listener cancelled never gets here. The blow shows as
// physical damage, so it adds up with a physical hit like any quick hits.
void __cdecl OnCrushingBlow(
        const D2RL::PluginContext*,
        D2RL::Combat::CrushingBlowEvent* event,
        void*) noexcept {
    if (!event || event->structSize < D2RL::Combat::CrushingBlowEventSize
            || event->target.type != D2RL::Lifecycle::UnitType::Monster
            || !FloatingDamage::IsGameplayActive()) return;
    const auto loss = FloatingDamage::HpLoss::LossFromCrushingBlow(*event);
    PendingBlowCheck = {event->target.id, loss};
    QueueCommittedVisibleLoss(
        event->target.id,
        loss,
        FloatingDamage::Kind::Normal,
        FloatingDamage::Element::Physical,
        LossSource::CrushingBlow);
}

void __cdecl OnLifeTick(
        const D2RL::PluginContext*,
        D2RL::Combat::LifeTickEvent* event,
        void*) noexcept {
    if (!event || event->structSize
                < offsetof(D2RL::Combat::LifeTickEvent, selectedCredit)
            || !FloatingDamage::IsGameplayActive()) return;
    const auto loss = FloatingDamage::HpLoss::LossFromLifeTick(*event);
    std::uint32_t targetId{};
    if (loss.popup <= 0 || !TryGetMonsterId(event->unit, targetId)) return;
    QueueCommittedVisibleLoss(
        targetId,
        loss,
        FloatingDamage::Kind::Normal,
        FloatingDamage::HpLoss::ElementFromTickState(event->stateId),
        LossSource::Periodic);
}

void UnregisterCombatListeners() noexcept {
    for (auto& handle : CombatListeners) {
        if (CombatService && Context
                && handle != D2RL::Combat::InvalidHandle)
            (void)CombatService->unregisterListener(Context, handle);
        handle = D2RL::Combat::InvalidHandle;
    }
}

void LogRefusal(const char* reason) noexcept {
    D2RL::LogErrorF(Context, "FloatingDamage: plugin refused: %s.", reason);
}

bool BindServices() noexcept {
    (void)Context->QueryService(&CombatService);
    (void)Context->QueryService(&UnitService);
    (void)Context->QueryService(&OverlayService);
    const char* missing = FloatingDamage::HpLoss::MissingService(
        CombatService, UnitService);
    if (missing == nullptr && !D2RL::HasOverlayServiceField(
            OverlayService, D2RL::OverlayServiceUnitToScreenFieldEnd))
        missing = "the loader has no overlay text or unit projection";
    if (missing == nullptr) return true;
    char reason[192]{};
    std::snprintf(
        reason,
        sizeof(reason),
        "%s; this build needs D2RLoader 1.4.2 or later",
        missing);
    LogRefusal(reason);
    CombatService = nullptr;
    UnitService = nullptr;
    OverlayService = nullptr;
    return false;
}

bool RegisterCombatListeners() noexcept {
    namespace Combat = D2RL::Combat;
    constexpr auto Last = std::numeric_limits<std::int32_t>::min();
    const Combat::HitListener hit{
        .structSize = Combat::HitListenerSize,
        .priority = Last,
        .callback = OnHit,
    };
    const Combat::HitResultListener result{
        .structSize = Combat::HitResultListenerSize,
        .priority = Last,
        .callback = OnHitResult,
    };
    const Combat::LifeTickListener tick{
        .structSize = Combat::LifeTickListenerSize,
        .priority = Last,
        .callback = OnLifeTick,
    };
    const char* refused = nullptr;
    if (CombatService->registerHitListener(
            Context, &hit, &CombatListeners[0]) != Combat::Result::Success)
        refused = "the loader refused the hit listener";
    else if (CombatService->registerHitResultListener(
            Context, &result, &CombatListeners[1]) != Combat::Result::Success)
        refused = "the loader refused the hit result listener";
    else if (CombatService->registerLifeTickListener(
            Context, &tick, &CombatListeners[2]) != Combat::Result::Success)
        refused = "the loader refused the life tick listener";
    if (refused == nullptr) {
        const Combat::CrushingBlowListener blow{
            .structSize = Combat::CrushingBlowListenerSize,
            .priority = Last,
            .callback = OnCrushingBlow,
        };
        if (!FloatingDamage::HpLoss::HasCrushingBlowListener(CombatService)
                || CombatService->registerCrushingBlowListener(
                    Context, &blow, &CombatListeners[3])
                    != Combat::Result::Success) {
            CombatListeners[3] = Combat::InvalidHandle;
            Context->LogWarn(
                "FloatingDamage: Crushing Blow numbers are off: the loader has no Crushing Blow listener for this plugin.");
        }
        return true;
    }
    UnregisterCombatListeners();
    LogRefusal(refused);
    return false;
}

bool StartDrawing() noexcept {
    Fonts.Bind(Context, OverlayService);
    D2RL::Overlay::FrameListenerRegistration registration{};
    registration.structSize = D2RL::Overlay::FrameListenerRegistrationSize;
    registration.phase = D2RL::Overlay::Phase::AfterGameUi;
    registration.callback = OnFrame;
    if (OverlayService->registerFrameListener(
            Context, &registration, &FrameListener)
            == D2RL::Overlay::Result::Success)
        return true;
    FrameListener = D2RL::Overlay::InvalidListenerHandle;
    LogRefusal("the loader refused the frame listener");
    return false;
}

// Zero before the first frame.
D2RL::Overlay::Metrics ScreenMetrics() noexcept {
    D2RL::Overlay::Metrics metrics{};
    metrics.structSize = D2RL::Overlay::MetricsSize;
    if (OverlayService)
        (void)OverlayService->getMetrics(Context, &metrics);
    return metrics;
}

auto ConsoleCommand(
    D2R::Game::Client*,
    const D2RL::ConsoleCommandContext* command,
    void*
) noexcept -> D2RL::ConsoleCommandResult {
    if (!command || !command->plugin) return D2RL::ConsoleCommandResult::Failed;
    const std::string action = Lower(command->args ? std::string(command->args, command->argsLength) : std::string{});
    const auto& config = FloatingDamage::GetConfig();
    const bool enabled = FloatingDamage::IsEnabled();

    if (action.empty() || action == "status") {
        char message[1280]{};
        const auto metrics = ScreenMetrics();
        const auto dps = FloatingDamage::CurrentDps();
        std::snprintf(
            message,
            sizeof(message),
            "FloatingDamage %s: enabled=%s; runtime=%s; diagnostics=%s; in_game=%s; input_action=%s; frames=%llu; captured=%llu; direct=%llu; periodic=%llu; rapid=%llu; unit_failures=%llu; life_differences=%llu; last_loss=%d->%d; blows=%llu; last_blow=%d->%d; life_shown=%llu; queued=%llu; top=%llu; origin=%llu; held=%llu; hidden=%llu; text_failures=%llu; active=%zu; pending=%zu; dps=%lld (life %lld in %.1f s); font=%d; display=%.0fx%.0f; scale=%.3f.",
            Info.version,
            enabled ? "true" : "false",
            RuntimeActive.load(std::memory_order_acquire) ? "active" : "not installed",
            config.diagnosticsEnabled ? "true" : "false",
            FloatingDamage::IsGameplayActive() ? "true" : "false",
            ToggleAction != D2RL::Input::InvalidHandle
                ? "registered"
                : "not registered",
            static_cast<unsigned long long>(DrawnFrames.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(CapturedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(DirectCapturedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(PeriodicCapturedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(RapidCapturedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(UnitInfoFailures.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(HitLifeDifferences.load(std::memory_order_relaxed)),
            LastLossBefore.load(std::memory_order_relaxed),
            LastLossAfter.load(std::memory_order_relaxed),
            static_cast<unsigned long long>(CrushingBlowCapturedEvents.load(std::memory_order_relaxed)),
            LastBlowBefore.load(std::memory_order_relaxed),
            LastBlowAfter.load(std::memory_order_relaxed),
            static_cast<unsigned long long>(CapturedLife.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(DisplayedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(TopPoints.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(OriginPoints.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(HeldPoints.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(ProjectionFailures.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(FloatingDamage::TextPainter::Failures()),
            FloatingDamage::ActiveCount(),
            FloatingDamage::PendingCount(),
            static_cast<long long>(dps.perSecond),
            static_cast<long long>(dps.life),
            dps.seconds,
            config.fontIndex,
            metrics.screenWidth,
            metrics.screenHeight,
            FloatingDamage::GetResolutionScale(metrics.screenHeight));
        command->plugin->WriteConsoleMessage(message);
        command->plugin->LogInfo(message);
        const std::string guests = FloatingDamage::Guests::Status();
        command->plugin->WriteConsoleMessage(guests.c_str());
        command->plugin->LogInfo(guests.c_str());
        return D2RL::ConsoleCommandResult::Handled;
    }
    if (action == "on" || action == "off" || action == "toggle") {
        const bool requestedEnabled = action == "toggle"
            ? !enabled
            : action == "on";
        if (!SaveEnabled(requestedEnabled))
            return D2RL::ConsoleCommandResult::Failed;
        FloatingDamage::Config saved = config;
        saved.enabled = requestedEnabled;
        FloatingDamage::SetConfig(saved);
        FloatingDamage::SetEnabled(requestedEnabled);
        if (requestedEnabled
                && !RuntimeActive.load(std::memory_order_acquire)) {
            command->plugin->WriteConsoleMessage(
                "Floating Damage enabled in the configuration; restart D2R to install it.");
        } else {
            command->plugin->WriteConsoleMessage(requestedEnabled
                ? "Floating Damage enabled."
                : "Floating Damage disabled; restart D2R to unload it completely.");
        }
        return D2RL::ConsoleCommandResult::Handled;
    }
    if (action == "preview") {
        if (!FloatingDamage::IsGameplayActive()) {
            command->plugin->WriteConsoleMessage(
                "Floating Damage preview is available only in game.");
            return D2RL::ConsoleCommandResult::Handled;
        }
        const auto metrics = ScreenMetrics();
        FloatingDamage::QueuePreviewBurstAt(
            metrics.screenWidth * 0.5f, metrics.screenHeight * 0.5f);
        command->plugin->WriteConsoleMessage("Floating Damage preview queued.");
        return D2RL::ConsoleCommandResult::Handled;
    }
    if (action == "reload") {
        if (!LoadConfig(ConfigLoad::Command))
            return D2RL::ConsoleCommandResult::Failed;
        command->plugin->WriteConsoleMessage(
            FloatingDamage::IsEnabled()
                    == RuntimeActive.load(std::memory_order_acquire)
                ? "Floating Damage configuration reloaded."
                : "Floating Damage configuration reloaded; restart D2R to apply the master switch.");
        return D2RL::ConsoleCommandResult::Handled;
    }
    if (action == "reset") {
        if (ModDefaultConfigToml.empty()
                || !Context->WriteConfig(ModDefaultConfigToml.c_str())
                || !LoadConfig(ConfigLoad::Command)) {
            return D2RL::ConsoleCommandResult::Failed;
        }
        command->plugin->WriteConsoleMessage(
            RuntimeActive.load(std::memory_order_acquire)
                ? "Floating Damage defaults restored and saved."
                : "Floating Damage defaults restored and saved; restart D2R to install it.");
        return D2RL::ConsoleCommandResult::Handled;
    }
    command->plugin->WriteConsoleMessage("Usage: floating-damage [status|on|off|toggle|preview|reload|reset].");
    return D2RL::ConsoleCommandResult::InvalidArguments;
}
} // namespace

// MapSense 2.4.0 starts its own renderer next to a DLL with this file name
// only when this returns true. Nothing here draws through DirectX, so the
// screen is always free. Remove it once no supported MapSense asks.
extern "C" __declspec(dllexport)
bool __cdecl RuffnecKkFloatingDamageUseMapSenseOverlayHost() noexcept {
    return true;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* {
    return &Info;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
    if (!D2RL::HasContext(context)
            || context->abiVersion != D2RL_PLUGIN_ABI_VERSION) {
        return false;
    }
    Context = context;
    LifecycleService = nullptr;
    InputService = nullptr;
    ToggleAction = D2RL::Input::InvalidHandle;
    GameJoinedListener = D2RL::Lifecycle::InvalidHandle;
    GameLeftListener = D2RL::Lifecycle::InvalidHandle;
    LocalPlayerReadyListener = D2RL::Lifecycle::InvalidHandle;
    RuntimeActive.store(false, std::memory_order_release);
    FloatingDamage::SetGameplayActive(false);
    const auto* runtimeBuild = D2RL::GetBuildName(context);
    D2RL::LogInfoF(
        context,
        "FloatingDamage: observed D2R build-name=%s; no game code is read or changed.",
        runtimeBuild && runtimeBuild[0] != '\0'
            ? runtimeBuild
            : "unknown");
    const std::string_view activeMod =
        context->activeMod ? context->activeMod : "";
    const bool defaultShowDps =
        FloatingDamage::DefaultShowDpsCounterForMod(activeMod);
    try {
        ModDefaultConfigToml = FloatingDamage::DefaultConfigTomlForMod(
            RuffnecKk::FloatingDamage::DefaultConfigToml, activeMod);
    }
    catch (...) {
        context->LogError("FloatingDamage: default configuration could not be prepared.");
        return false;
    }
    bool modDefaultApplied{};
    if (!context->EnsureConfig(ModDefaultConfigToml.c_str())
            || !ApplyModDefaultToShippedConfig(activeMod, modDefaultApplied)
            || !LoadConfig(ConfigLoad::Start)) {
        context->LogError("FloatingDamage: configuration could not be created or read.");
        return false;
    }
    D2RL::LogInfoF(
        context,
        "FloatingDamage check: config defaults for active mod %s: "
        "show_dps_counter default=%s; mod default applied=%s; configured=%s.",
        activeMod.empty() ? "<none>" : context->activeMod,
        defaultShowDps ? "on" : "off",
        modDefaultApplied ? "yes" : "no",
        FloatingDamage::GetConfig().showDpsCounter ? "on" : "off");

    D2RL::ConsoleCommandRegistration registration = D2RL::MakeConsoleCommand(
        "floating-damage", ConsoleCommand, "Control Floating Damage and show its status.");
    registration.usage = "floating-damage [status|on|off|toggle|preview|reload|reset]";
    if (!context->RegisterConsoleCommand(registration)) {
        context->LogWarn("FloatingDamage: console command could not be registered.");
    }
    if (!FloatingDamage::GetConfig().enabled) {
        // Turning it on in the file then says that D2R must restart.
        RegisterConfigListener();
        D2RL::LogInfoF(
            context,
            "Floating Damage %s by RuffnecKk disabled; no input action, drawing or combat listener was installed.",
            Info.version);
        return true;
    }
    if (!RegisterInputAction())
        return false;
    if (!RegisterLifecycleListeners()) {
        UnregisterInputAction();
        return false;
    }
    FloatingDamage::SetTargetScreenPositionProvider(TryProjectTargetToScreen);
    if (!BindServices() || !StartDrawing() || !RegisterCombatListeners()) {
        StopDrawing();
        FloatingDamage::SetTargetScreenPositionProvider(nullptr);
        UnregisterLifecycleListeners();
        LifecycleService = nullptr;
        UnregisterInputAction();
        return false;
    }
    FloatingDamage::Guests::Start(context);
    RegisterConfigListener();
    RuntimeActive.store(true, std::memory_order_release);
    D2RL::LogInfoF(context, "FloatingDamage %s active with direct and periodic HP-loss capture (source=CombatService hit, hit result and life tick listeners), drawing=OverlayService.", Info.version);
    return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
    const bool wasRuntimeActive = RuntimeActive.exchange(
        false, std::memory_order_acq_rel);
    FloatingDamage::SetGameplayActive(false);
    UnregisterConfigListener();
    UnregisterCombatListeners();
    FloatingDamage::Guests::Stop();
    UnregisterInputAction();
    UnregisterLifecycleListeners();
    StopDrawing();
    FloatingDamage::SetTargetScreenPositionProvider(nullptr);
    if (Context && FloatingDamage::DiagnosticsEnabled()
            && wasRuntimeActive) {
        D2RL::LogInfoF(
            Context,
            "FloatingDamage stopped: frames=%llu; captured=%llu; direct=%llu; periodic=%llu; queued=%llu; text_failures=%llu.",
            static_cast<unsigned long long>(DrawnFrames.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(CapturedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(DirectCapturedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(PeriodicCapturedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(DisplayedEvents.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(FloatingDamage::TextPainter::Failures()));
    }
    UnitInfoFailures.store(0, std::memory_order_relaxed);
    HitLifeDifferences.store(0, std::memory_order_relaxed);
    CrushingBlowCapturedEvents.store(0, std::memory_order_relaxed);
    RapidCapturedEvents.store(0, std::memory_order_relaxed);
    CapturedLife.store(0, std::memory_order_relaxed);
    BlowCheckLogged.store(false, std::memory_order_relaxed);
    DirectCheckLogged.store(false, std::memory_order_relaxed);
    PeriodicCheckLogged.store(false, std::memory_order_relaxed);
    LastConfigText.reset();
    LifecycleService = nullptr;
    InputService = nullptr;
    CombatService = nullptr;
    UnitService = nullptr;
    Context = nullptr;
}
