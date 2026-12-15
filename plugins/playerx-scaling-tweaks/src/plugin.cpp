#include <D2RLPlugin/api.h>
#include <RuffnecKk/tracked_native_transform_d2rl.hpp>

#include "default_config.hpp"
#include "stat_service.hpp"
#include "native_fingerprint.hpp"
#include "player_scaling_policy.hpp"
#include "players_command.hpp"
#include "player_controls.hpp"
#include "settings_menu.hpp"
#include "settings_file.hpp"
#include "i_hate_tomls_client.h"
#include "hud/player_hud_slider.hpp"
#include "hud/slider_policy.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" void PlayerXPlayersAtoiSite();
extern "C" void PlayerXPlayersApplySite();
extern "C" void PlayerXMonsterOffenseSite();
extern "C" void PlayerXNoDropCountSite();
extern "C" void PlayerXNoDropCapSite();
extern "C" void* gPlayerXPlayersAtoiContinuation{};
extern "C" void* gPlayerXPlayersApplyContinuation{};
extern "C" void* gPlayerXMonsterOffenseContinuation{};
extern "C" void* gPlayerXNoDropCountContinuation{};
extern "C" void* gPlayerXNoDropCapContinuation{};

namespace {

using namespace ruffneckk::player_scaling;

constexpr wchar_t ConfigFileName[] =
    L"ruffneckk-playerx-scaling-tweaks.toml";

using PlayersAtoiFn = std::int32_t(__fastcall*)(const char*) noexcept;
using SetPlayerCountFn = void(__fastcall*)(void*, std::int32_t) noexcept;
using SetOfflineDifficultyRangeFn = void(__fastcall*)(
    void*, std::int32_t, std::int32_t) noexcept;
using GetOfflineDifficultySettingFn = void*(__fastcall*)() noexcept;
using GetPlayerCountBonusFn = void(__fastcall*)(
    void*, std::int32_t*, void*, void*) noexcept;
using GetPlayerCountFn = std::int32_t(__fastcall*)(void*) noexcept;
using GetCommandModeFn = std::int32_t(__fastcall*)() noexcept;
using CommitPlayersCommandFn = bool(__fastcall*)(std::int32_t) noexcept;

const D2RL::PluginContext* Context{};
std::uintptr_t Base{};
Config Settings{}; // Startup-only, also referenced by PlayerControls.
menu::State LiveSettings;
PluginMenu::Connection SettingsMenu;
std::filesystem::path SelectedConfigPath;
std::string LoadedConfigPath{"embedded defaults"};
HANDLE OwnershipMutex{};
PlayersAtoiFn RealPlayersAtoi{};
SetPlayerCountFn RealSetPlayerCount{};
SetOfflineDifficultyRangeFn RealSetOfflineDifficultyRange{};
GetOfflineDifficultySettingFn RealGetOfflineDifficultySetting{};
GetPlayerCountBonusFn RealGetPlayerCountBonus{};
const stats::StatService* Stats{};
std::atomic<std::uint64_t> StatReadFailures{};
std::atomic<std::uint32_t> OffenseCheckLines{};
std::atomic<std::uint32_t> NoDropCheckLines{};
std::atomic<std::uint32_t> LifeCheckLines{};
GetPlayerCountFn RealGetPlayerCount{};
GetCommandModeFn RealGetCommandMode{};
CommitPlayersCommandFn RealCommitPlayersCommand{};
PlayerControls Controls{};
players_hud_slider::PlayerHudSlider HudSlider;
const D2RL::ThreadServiceV1* HudThreads{};
std::atomic_int32_t PendingHudPlayers{1};
std::atomic_bool Operational{};
std::atomic<std::uint64_t> CommandClamps{};
std::atomic<std::uint64_t> BonusAdjustments{};
std::atomic<std::uint64_t> OffenseAdjustments{};
std::atomic<std::uint64_t> NoDropAdjustments{};
thread_local std::int32_t RequestedPlayers{1};
thread_local bool HasRequestedPlayers{};

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .apiVersion = D2RL_PLUGIN_API_VERSION,
    .id = "ruffneckk-playerx-scaling-tweaks",
    .name = "PlayerX Scaling Tweaks",
    .version = "1.3.2+v141.1",
    .author = "RuffnecKk",
    .description = "Tweaks player-count floors and independent scaling caps.",
    .flags = D2RL::PluginFlags::Shared | D2RL::PluginFlags::NativeHooks,
};

template<class Function>
auto At(std::uintptr_t rva) noexcept -> Function {
    return reinterpret_cast<Function>(Base + rva);
}

auto IsReadableRange(
        std::uintptr_t address,
        std::size_t size) noexcept -> bool {
    if (size == 0) return true;
    if (address > (std::numeric_limits<std::uintptr_t>::max)() - size) {
        return false;
    }
    const auto end = address + size;
    auto cursor = address;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(
                reinterpret_cast<const void*>(cursor), &memory,
                sizeof(memory)) != sizeof(memory)
                || memory.State != MEM_COMMIT
                || (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0
                || memory.RegionSize == 0) {
            return false;
        }
        const auto baseProtection = memory.Protect & 0xFF;
        if (baseProtection != PAGE_READONLY
                && baseProtection != PAGE_READWRITE
                && baseProtection != PAGE_WRITECOPY
                && baseProtection != PAGE_EXECUTE_READ
                && baseProtection != PAGE_EXECUTE_READWRITE
                && baseProtection != PAGE_EXECUTE_WRITECOPY) {
            return false;
        }
        const auto regionBase = reinterpret_cast<std::uintptr_t>(
            memory.BaseAddress);
        if (regionBase > (std::numeric_limits<std::uintptr_t>::max)()
                - memory.RegionSize) {
            return false;
        }
        const auto regionEnd = regionBase + memory.RegionSize;
        if (cursor < regionBase || cursor >= regionEnd) return false;
        cursor = (std::min)(end, regionEnd);
    }
    return true;
}

template<class Value>
auto TryRead(
        const void* base,
        std::size_t offset,
        Value& value) noexcept -> bool {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (!address
            || address > (std::numeric_limits<std::uintptr_t>::max)()
                - offset) {
        return false;
    }
    const auto source = address + offset;
    if (!IsReadableRange(source, sizeof(Value))) return false;
    std::memcpy(&value, reinterpret_cast<const void*>(source), sizeof(Value));
    return true;
}

template<std::size_t Size>
auto Matches(
        std::uintptr_t rva,
        const std::array<std::uint8_t, Size>& expected) noexcept -> bool {
    if (!Base
            || Base > (std::numeric_limits<std::uintptr_t>::max)() - rva) {
        return false;
    }
    const auto address = Base + rva;
    return IsReadableRange(address, expected.size())
        && std::memcmp(reinterpret_cast<const void*>(address),
            expected.data(), expected.size()) == 0;
}

auto IsMonsterPlayerCountExempt(void* monster) noexcept -> bool {
    void* unitData{};
    void* monsterRecord{};
    std::uint8_t nonEvilAlignment{};
    return !TryRead(monster, 0x10, unitData)
        || !TryRead(unitData, 0, monsterRecord)
        || !TryRead(monsterRecord, 0x87, nonEvilAlignment)
        || nonEvilAlignment != 0;
}

auto ConfigCandidates() -> std::vector<std::filesystem::path> {
    std::filesystem::path activeModConfigDirectory;
    std::filesystem::path scopeConfigDirectory;
    if (Context && Context->activeMod && Context->activeMod[0] != '\0'
            && Context->modSupportDirectory
            && Context->modSupportDirectory[0] != L'\0') {
        activeModConfigDirectory =
            std::filesystem::path(Context->modSupportDirectory) / L"config";
    }
    if (Context && Context->pluginConfigPath
            && Context->pluginConfigPath[0] != L'\0') {
        scopeConfigDirectory =
            std::filesystem::path(Context->pluginConfigPath).parent_path();
    }
    std::error_code currentPathError;
    const auto currentPath = std::filesystem::current_path(currentPathError);
    const auto globalConfigDirectory = currentPathError
        ? std::filesystem::path{}
        : currentPath / L"d2rloader" / L"config";
    return BuildConfigCandidates(
        activeModConfigDirectory,
        scopeConfigDirectory,
        globalConfigDirectory,
        ConfigFileName);
}

auto MaterializeDefaultConfig(
        const std::vector<std::filesystem::path>& candidates) noexcept -> bool {
    std::filesystem::path path;
    if (Context && Context->pluginConfigPath
            && Context->pluginConfigPath[0] != L'\0') {
        path = std::filesystem::path(
            Context->pluginConfigPath).parent_path() / ConfigFileName;
    } else if (!candidates.empty()) {
        path = candidates.front();
    }
    if (path.empty()) return false;
    try {
        std::error_code directoryError;
        std::filesystem::create_directories(path.parent_path(), directoryError);
        if (directoryError) return false;
        const auto handle = CreateFileW(
            path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return false;
        DWORD written{};
        const auto size = static_cast<DWORD>(sizeof(DefaultConfig) - 1);
        const auto ok = WriteFile(
            handle, DefaultConfig, size, &written, nullptr) != FALSE
            && written == size;
        CloseHandle(handle);
        if (!ok) {
            (void)DeleteFileW(path.c_str());
            return false;
        }
        LoadedConfigPath = path.string();
        SelectedConfigPath = path;
        return true;
    } catch (...) {
        return false;
    }
}

auto LoadConfig() noexcept -> bool {
    Settings = {};
    LoadedConfigPath = "embedded defaults";
    SelectedConfigPath.clear();
    const auto candidates = ConfigCandidates();
    for (const auto& path : candidates) {
        std::error_code statusError;
        if (!std::filesystem::is_regular_file(path, statusError)) continue;
        try {
            std::ifstream input(path, std::ios::binary);
            if (!input.is_open()) {
                throw std::runtime_error("configuration file cannot be opened");
            }
            const std::string text{
                std::istreambuf_iterator<char>(input),
                std::istreambuf_iterator<char>()};
            Config parsed{};
            std::string error;
            if (!ParseToml(text, parsed, error)) {
                throw std::invalid_argument(error);
            }
            Settings = parsed;
            LoadedConfigPath = path.string();
            SelectedConfigPath = path;
            return true;
        } catch (const std::exception& exception) {
            const auto message = std::string("PlayerX Scaling Tweaks: invalid ")
                + path.string() + " (" + exception.what() + ").";
            Context->LogError(message.c_str());
            return false;
        }
    }
    if (MaterializeDefaultConfig(candidates)) {
        const auto message = std::string(
            "PlayerX Scaling Tweaks: created default configuration at ")
            + LoadedConfigPath + ".";
        Context->LogInfo(message.c_str());
    } else {
        Context->LogWarn(
            "PlayerX Scaling Tweaks: no TOML was found or created; embedded defaults are active.");
    }
    return true;
}

auto AcquireOwnership() noexcept -> bool {
    wchar_t ownershipMutexName[96]{};
    if (swprintf_s(
            ownershipMutexName,
            L"Local\\RuffnecKk.PlayerXScalingTweaks.NativeOwner.v1.%lu",
            static_cast<unsigned long>(GetCurrentProcessId())) < 0) {
        return false;
    }
    OwnershipMutex = CreateMutexW(nullptr, FALSE, ownershipMutexName);
    if (!OwnershipMutex) return false;
    if (GetLastError() != ERROR_ALREADY_EXISTS) return true;
    CloseHandle(OwnershipMutex);
    OwnershipMutex = nullptr;
    Context->LogError(
        "PlayerX Scaling Tweaks: another global or mod-local instance already owns the native hooks.");
    return false;
}

void ReleaseOwnership() noexcept {
    if (!OwnershipMutex) return;
    CloseHandle(OwnershipMutex);
    OwnershipMutex = nullptr;
}

// The monster offense and NoDrop cap call sites read one monster stat through
// the loader's StatService (Effective value, the value GetUnitStat returned).
auto BindStatService() noexcept -> bool {
    Stats = nullptr;
    const void* raw = nullptr;
    const auto result = Context->QueryService(
        stats::StatServiceId, stats::StatServiceAbiVersion, &raw);
    const auto* service = static_cast<const stats::StatService*>(raw);
    if (result != D2RL::ServiceQueryResult::Success
            || !stats::HasReadUnitStat(service)) {
        char message[320]{};
        std::snprintf(
            message, sizeof(message),
            "PlayerX Scaling Tweaks: StatService unavailable (query=%u); "
            "monster offense and NoDrop cap scaling need it; plugin refused.",
            static_cast<unsigned>(result));
        Context->LogError(message);
        return false;
    }
    Stats = service;
    return true;
}

auto ReadMonsterStat(
        void* monster, std::int32_t statId, std::int32_t layer) noexcept
        -> std::optional<std::int32_t> {
    const auto* service = Stats;
    std::int32_t value{};
    if (service == nullptr || monster == nullptr || statId < 0) {
        StatReadFailures.fetch_add(1, std::memory_order_relaxed);
        return std::nullopt;
    }
    const auto result = service->readUnitStat(
        Context, monster, static_cast<std::uint32_t>(statId),
        static_cast<std::uint16_t>(layer), stats::ValueKind::Effective,
        &value);
    if (result != stats::Result::Success) {
        if (StatReadFailures.fetch_add(1, std::memory_order_relaxed) == 0
                && Context != nullptr) {
            char message[256]{};
            std::snprintf(
                message, sizeof(message),
                "PlayerX: StatService readUnitStat(stat=%d, layer=%d) refused (%s); "
                "this scaling adjustment is skipped and the hook returns 0.",
                statId, layer, stats::ResultLabel(result));
            Context->LogWarn(message);
        }
        return std::nullopt;
    }
    return value;
}

void LogScalingCheck(
        const char* site,
        std::int32_t statId, std::int32_t layer, std::int32_t observed,
        std::int32_t adjusted, std::int32_t floor,
        std::int32_t cap) noexcept {
    if (Context == nullptr) {
        return;
    }
    char message[320]{};
    std::snprintf(
        message, sizeof(message),
        "PlayerX check: %s stat=%d layer=%d read=StatService result=success observed=%d "
        "adjusted=%d floor=%d cap=%d.",
        site, statId, layer, observed, adjusted, floor, cap);
    Context->LogInfo(message);
}

void LogLifeCheck(
        std::int32_t observed, std::int32_t adjusted,
        std::int32_t nativeLife, std::int32_t life,
        std::int32_t floor, std::int32_t cap) noexcept {
    if (Context == nullptr) {
        return;
    }
    char message[256]{};
    std::snprintf(
        message, sizeof(message),
        "PlayerX check: monster-life observed=%d adjusted=%d native=%d life=%d "
        "floor=%d cap=%d.",
        observed, adjusted, nativeLife, life, floor, cap);
    Context->LogInfo(message);
}

auto ValidateNativeFingerprint() noexcept -> bool {
    if (!Matches(native::GetPlayerCountArtificialCapRva, native::GetPlayerCountArtificialCap)
        || !Matches(native::GetPlayerCountArtificialCapTailRva, native::GetPlayerCountArtificialCapTail)) {
        Context->LogError("PlayerX: HUD player-count read witness mismatch; nothing was patched.");
        return false;
    }

    if (!BindStatService()) {
        return false;
    }
    struct Check {
        bool matched;
        const char* label;
    };
    const Check checks[]{
        {Matches(native::ArtificialPlayerCountSetterRva,
            native::ArtificialPlayerCountSetterEntry),
         "artificial player-count setter and previous-value rejection"},
        {Matches(native::PlayersCommandModeRva, native::PlayersCommandModeEntry),
         "/players mode getter"},
        {Matches(native::PlayersCommandCommitRva, native::PlayersCommandCommitEntry),
         "/players post-setting commit"},
        {Matches(native::PlayersCommandCommitCallRva, native::PlayersCommandCommitCall),
         "/players post-setting commit callsite"},
        {Matches(native::PlayersAtoiCallRva, native::PlayersAtoiCall),
         "/players parser callsite"},
        {Matches(native::PlayersApplyCallRva, native::PlayersApplyCall),
         "/players apply callsite"},
        {Matches(native::PlayersRecognitionGateRva,
            native::PlayersRecognitionGateContext),
         "/players recognition dispatcher"},
        {Matches(native::PlayersAtoiRva, native::PlayersAtoiEntry),
         "/players numeric parser"},
        {Matches(native::SetPlayerCountRva, native::SetPlayerCountEntry),
         "player-count setter"},
        {Matches(native::SetOfflineDifficultyRangeRva,
            native::SetOfflineDifficultyRangeEntry),
         "Offline Difficulty range setter"},
        {Matches(native::SetOfflineDifficultyRangeArgumentContextRva,
            native::SetOfflineDifficultyRangeArgumentContext),
         "Offline Difficulty range-setter ABI"},
        {Matches(native::OfflineDifficultySecondaryGetterRva,
            native::OfflineDifficultySecondaryGetterEntry),
         "Offline Difficulty setting getter"},
        {Matches(native::OfflineDifficultySecondaryGetterReturnRva,
            native::OfflineDifficultySecondaryGetterReturnContext),
         "Offline Difficulty setting return"},
        {Matches(native::PlayersOfflineDifficultySetterContextRva,
            native::PlayersOfflineDifficultySetterContext),
         "Offline Difficulty getter-to-setter ABI"},
        {Matches(native::GetPlayerCountBonusRva,
            native::GetPlayerCountBonusEntry),
         "monster player-count bonus"},
        {Matches(native::MonsterScalingEligibilityContextRva,
            native::MonsterScalingEligibilityContext),
         "monster scaling eligibility layout"},
        {Matches(native::PlayerCountBonusOutputContextRva,
            native::PlayerCountBonusOutputContext),
         "monster player-count output layout"},
        {Matches(native::PlayerCountDifficultyOutputContextRva,
            native::PlayerCountDifficultyOutputContext),
         "monster difficulty output layout"},
        {Matches(native::GetPlayerCountRva, native::GetPlayerCountEntry),
         "game player-count getter"},
        {Matches(native::GetPlayerCountRealCountContextRva,
            native::GetPlayerCountRealCountContext),
         "real connected-player count dataflow"},
        {Matches(native::GetPlayerCountArtificialCapRva,
            native::GetPlayerCountArtificialCap),
         "artificial player-count maximum"},
        {Matches(native::GetPlayerCountArtificialCapTailRva,
            native::GetPlayerCountArtificialCapTail),
         "real player-count return tail"},
        {Matches(native::OfflineDifficultyPrimaryRangeRva,
            native::OfflineDifficultyPrimaryRange),
         "primary Offline Difficulty initializer"},
        {Matches(native::OfflineDifficultyPrimaryFallbackRva,
            native::OfflineDifficultyPrimaryFallback),
         "primary Offline Difficulty fallback"},
        {Matches(native::OfflineDifficultySecondaryRangeRva,
            native::OfflineDifficultySecondaryRange),
         "secondary Offline Difficulty initializer"},
        {Matches(native::OfflineDifficultySecondaryFallbackRva,
            native::OfflineDifficultySecondaryFallback),
         "secondary Offline Difficulty fallback"},
        {Matches(native::MonsterDamageStatCallRva,
            native::MonsterDamageStatCall),
         "monster offense player-count callsite"},
        {Matches(0x588EEF, native::MonsterDamageContext),
         "monster offense ABI context"},
        {Matches(native::NoDropPlayerCountCallRva,
            native::NoDropPlayerCountCall),
         "NoDrop player-count callsite"},
        {Matches(native::NoDropMonsterCapCallRva,
            native::NoDropMonsterCapCall),
         "NoDrop monster-count cap callsite"},
        {Matches(0x440A76, native::NoDropPlayerCountContext),
         "NoDrop player-count ABI context"},
        {Matches(0x440A8C, native::NoDropFormulaContext),
         "NoDrop source-combination formula"},
        {Matches(native::NoDropMonsterCapContextRva,
            native::NoDropMonsterCapContext),
         "NoDrop monster-count cap context"},
    };
    for (const auto& check : checks) {
        if (check.matched) continue;
        char message[256]{};
        std::snprintf(
            message, sizeof(message),
            "PlayerX Scaling Tweaks: %s signature mismatch; plugin refused.",
            check.label);
        Context->LogError(message);
        return false;
    }
    char message[256]{};
    const auto* build = D2RL::GetBuildName(Context);
    std::snprintf(
        message, sizeof(message),
        "PlayerX Scaling Tweaks: validating the complete native fingerprint succeeded; observed build-name=%s is diagnostic only.",
        build && build[0] != '\0' ? build : "<unavailable>");
    Context->LogInfo(message);
    return true;
}

auto __fastcall HookPlayersAtoi(const char* text) noexcept -> std::int32_t {
    const auto parsed = RealPlayersAtoi(text);
    RequestedPlayers = parsed;
    HasRequestedPlayers = true;
    return parsed;
}

void __fastcall HookSetPlayerCount(
        void* session,
        std::int32_t nativeCount) noexcept {
    const auto requested = HasRequestedPlayers ? RequestedPlayers : nativeCount;
    HasRequestedPlayers = false;
    const auto clamped = ApplyPlayersCommand(
        session, requested, Settings,
        RealSetOfflineDifficultyRange, RealSetPlayerCount);
    if (clamped != requested) {
        CommandClamps.fetch_add(1, std::memory_order_relaxed);
    }
}

void __fastcall HookGetPlayerCountBonus(
        void* game,
        std::int32_t* output,
        void* room,
        void* monster) noexcept {
    const auto snapshot = LiveSettings.Read();
    const auto& settings = *snapshot;
    RealGetPlayerCountBonus(game, output, room, monster);
    if (!Operational.load(std::memory_order_acquire) || !output) return;

    // A non-positive native count is an explicit engine exemption. Preserve
    // all five outputs exactly as returned instead of turning that exemption
    // into the configured baseline.
    if (!HasNativePlayerCountScaling(output[4])
            || IsMonsterPlayerCountExempt(monster)) {
        return;
    }

    const auto observed = NormalizePlayerCount(output[4]);
    const auto baseline = (std::max)(
        observed, settings.minimumScalingPlayers);
    const auto lifeCount = ResolveScalingCount(
        observed, settings.minimumScalingPlayers, settings.monsterLife);
    const auto experienceCount = ResolveScalingCount(
        observed, settings.minimumScalingPlayers,
        settings.monsterExperience);
    const auto nativeLife = output[0];
    // An unchanged count keeps the native life output as returned. A changed
    // count is read from the same live table the native reader uses, so a
    // table patched by the mod (pd2rX: +70% per player) is preserved.
    std::array<std::int32_t, native::MonsterLifeBonusTableSlots> lifeTable{};
    const auto tableAddress = Base + native::MonsterLifeBonusTableRva;
    if (lifeCount != observed
            && !IsReadableRange(tableAddress, sizeof(lifeTable))) {
        return;
    }
    if (lifeCount != observed) {
        std::memcpy(lifeTable.data(),
            reinterpret_cast<const void*>(tableAddress), sizeof(lifeTable));
    }
    const auto newLife = lifeCount == observed
        ? nativeLife
        : MonsterLifeBonusPercent(lifeCount, lifeTable);
    const auto newExperience = MonsterExperienceBonusPercent(experienceCount);
    if (TryReserveScalingCheck(settings, LifeCheckLines)) {
        LogLifeCheck(observed, lifeCount, nativeLife, newLife,
            settings.minimumScalingPlayers,
            settings.monsterLife.maximumPlayers);
    }
    if (output[0] != newLife || output[1] != newExperience
            || output[4] != baseline) {
        BonusAdjustments.fetch_add(1, std::memory_order_relaxed);
    }
    output[0] = newLife;
    output[1] = newExperience;
    output[4] = baseline;
}

auto __fastcall HookMonsterOffensePlayerCount(
        void* monster,
        std::int32_t statId,
        std::int32_t layer) noexcept -> std::int32_t {
    const auto snapshot = LiveSettings.Read();
    const auto& settings = *snapshot;
    const auto read = ReadMonsterStat(monster, statId, layer);
    if (!read) return 0;
    const auto observed = *read;
    if (!Operational.load(std::memory_order_acquire)) return observed;
    const auto adjusted = ResolveScalingCount(
        observed, settings.minimumScalingPlayers, settings.monsterOffense);
    if (adjusted != observed) {
        OffenseAdjustments.fetch_add(1, std::memory_order_relaxed);
    }
    if (TryReserveScalingCheck(settings, OffenseCheckLines)) {
        LogScalingCheck(
            "monster-offense", statId, layer, observed,
            adjusted, settings.minimumScalingPlayers,
            settings.monsterOffense.maximumPlayers);
    }
    return adjusted;
}

__declspec(noinline) auto __fastcall HookNoDropPlayerCount(
        void* game, std::int32_t* nearbyPartySlot) noexcept
        -> std::int32_t {
    const auto snapshot = LiveSettings.Read();
    const auto& settings = *snapshot;
    const auto observedPlayers = RealGetPlayerCount(game);
    if (!Operational.load(std::memory_order_acquire)
            || !IsNoDropAdjustmentEnabled(settings)) {
        return observedPlayers;
    }

    const auto observedNearby = *nearbyPartySlot;
    const auto adjusted = ResolveNoDropCounts(
        observedPlayers, observedNearby, EffectiveNoDropConfig(settings));
    if (adjusted.playersCommand != observedPlayers
            || adjusted.nearbyPartyMembers != observedNearby) {
        NoDropAdjustments.fetch_add(1, std::memory_order_relaxed);
    }
    *nearbyPartySlot = adjusted.nearbyPartyMembers;
    return adjusted.playersCommand;
}

__declspec(noinline) auto __fastcall HookNoDropMonsterCap(
        void* monster,
        std::int32_t statId,
        std::int32_t layer,
        const std::int32_t* effectiveNoDropSlot) noexcept -> std::int32_t {
    const auto snapshot = LiveSettings.Read();
    const auto& settings = *snapshot;
    const auto read = ReadMonsterStat(monster, statId, layer);
    if (!read) return 0;
    const auto observed = *read;
    if (!Operational.load(std::memory_order_acquire)
            || !IsNoDropAdjustmentEnabled(settings)) {
        return observed;
    }

    const auto effectiveNoDrop = NormalizePlayerCount(*effectiveNoDropSlot);
    const auto adjusted = ResolveNoDropMonsterCap(
        observed, effectiveNoDrop,
        IsNoDropPartySimulationEnabled(settings), settings.noDrop.minimumEffectivePlayers);
    if (adjusted != observed) {
        NoDropAdjustments.fetch_add(1, std::memory_order_relaxed);
    }
    if (TryReserveScalingCheck(settings, NoDropCheckLines)) {
        LogScalingCheck(
            "nodrop-cap", statId, layer, observed, adjusted,
            settings.noDrop.minimumEffectivePlayers, effectiveNoDrop);
    }
    return adjusted;
}

auto InstallBattleNetSimulationPatches() noexcept -> bool {
    const auto patchBytes = [](std::uintptr_t rva, const auto& expected,
            const auto& replacement) noexcept {
        return Context->PatchBytes(
            rva,
            expected.data(),
            static_cast<std::uint32_t>(expected.size()),
            replacement.data(),
            static_cast<std::uint32_t>(replacement.size()));
    };
    if (patchBytes(
            native::PlayersRecognitionGatePatchRva,
            native::PlayersRecognitionGateOriginal,
            native::PlayersRecognitionGatePatched)
            && patchBytes(
                native::GetPlayerCountArtificialCapRva,
                native::GetPlayerCountArtificialCap,
                native::GetPlayerCountArtificialCapPatched)
            && patchBytes(
                native::OfflineDifficultyPrimaryRangePatchRva,
                native::OfflineDifficultyRangeOriginal,
                native::OfflineDifficultyRangePatched)
            && patchBytes(
                native::OfflineDifficultyPrimaryFallbackRva,
                native::OfflineDifficultyFallbackOriginal,
                native::OfflineDifficultyFallbackPatched)
            && patchBytes(
                native::OfflineDifficultySecondaryRangePatchRva,
                native::OfflineDifficultyRangeOriginal,
                native::OfflineDifficultyRangePatched)
            && patchBytes(
                native::OfflineDifficultySecondaryFallbackRva,
                native::OfflineDifficultyFallbackOriginal,
                native::OfflineDifficultyFallbackPatched)) {
        return true;
    }
    Context->LogError(
        "PlayerX Scaling Tweaks: Battle.net simulation patch reservation failed; Loader rollback required.");
    return false;
}

auto InstallHooks() noexcept -> bool {
    // Updating the Offline Difficulty setting is not enough: its observer
    // calls this second setter, which otherwise discards every value above 8.
    // Command/startup/hotkey inputs still pass through the configured bounds.
    if (!Settings.battleNetSimulationEnabled
            && Settings.maximumCommandPlayers > 8
            && !Context->PatchBytes(native::ArtificialPlayerCountLimitRva,
                native::ArtificialPlayerCountLimitOriginal.data(),
                static_cast<std::uint32_t>(native::ArtificialPlayerCountLimitOriginal.size()),
                native::ArtificialPlayerCountLimitPatched.data(),
                static_cast<std::uint32_t>(native::ArtificialPlayerCountLimitPatched.size()))) {
        Context->LogError(
            "PlayerX Scaling Tweaks: artificial player-count limit reservation failed; Loader rollback required.");
        return false;
    }
    // All five sites are complete five-byte CALL instructions. The Loader
    // owns their inline hooks; each assembly replacement resumes at +5.
    gPlayerXPlayersAtoiContinuation =
        reinterpret_cast<void*>(Base + native::PlayersAtoiCallRva + 5);
    gPlayerXPlayersApplyContinuation =
        reinterpret_cast<void*>(Base + native::PlayersApplyCallRva + 5);
    gPlayerXMonsterOffenseContinuation =
        reinterpret_cast<void*>(Base + native::MonsterDamageStatCallRva + 5);
    gPlayerXNoDropCountContinuation =
        reinterpret_cast<void*>(Base + native::NoDropPlayerCountCallRva + 5);
    gPlayerXNoDropCapContinuation =
        reinterpret_cast<void*>(Base + native::NoDropMonsterCapCallRva + 5);
    const auto installSite = [](std::uintptr_t rva, const auto& expected,
            void (*target)()) noexcept {
        return Context->InstallInlineHook(
            rva, expected.data(),
            static_cast<std::uint32_t>(expected.size()),
            target);
    };
    if (!installSite(native::PlayersAtoiCallRva,
            native::PlayersAtoiCall, &PlayerXPlayersAtoiSite)
            || !installSite(native::PlayersApplyCallRva,
                native::PlayersApplyCall, &PlayerXPlayersApplySite)
            || !installSite(native::MonsterDamageStatCallRva,
                native::MonsterDamageStatCall, &PlayerXMonsterOffenseSite)
            || !installSite(native::NoDropPlayerCountCallRva,
                native::NoDropPlayerCountCall, &PlayerXNoDropCountSite)
            || !installSite(native::NoDropMonsterCapCallRva,
                native::NoDropMonsterCapCall, &PlayerXNoDropCapSite)) {
        Context->LogError(
            "PlayerX Scaling Tweaks: managed callsite reservation failed; Loader rollback required.");
        return false;
    }
    if (!Context->InstallInlineHook(
            native::GetPlayerCountBonusRva,
            native::GetPlayerCountBonusEntry.data(),
            static_cast<std::uint32_t>(
                native::GetPlayerCountBonusEntry.size()),
            HookGetPlayerCountBonus,
            &RealGetPlayerCountBonus)) {
        Context->LogError(
            "PlayerX Scaling Tweaks: monster player-count bonus hook failed; Loader rollback required.");
        return false;
    }
    if (Settings.battleNetSimulationEnabled
            && !InstallBattleNetSimulationPatches()) {
        return false;
    }
    return true;
}

auto CanApplyPlayerControl() noexcept -> bool {
    return Operational.load(std::memory_order_acquire)
        && !Settings.battleNetSimulationEnabled
        && RealGetCommandMode && AllowsPlayersCommand(RealGetCommandMode());
}

auto ApplyPlayerControl(std::int32_t players) noexcept -> bool {
    if (!CanApplyPlayerControl()) return false;
    auto* setting = RealGetOfflineDifficultySetting();
    if (!setting) return false;
    const auto accepted = ApplyPlayersCommand(setting, players, Settings,
        RealSetOfflineDifficultyRange, RealSetPlayerCount);
    // Match the native command's post-setter step (ECX=0). The original
    // dispatcher ignores its result as well; do not run its chat-close step.
    (void)RealCommitPlayersCommand(0);
    char message[96]{};
    std::snprintf(message, sizeof(message), "PlayerX: players %d applied.", accepted);
    Context->WriteConsoleMessage(message);
    return true;
}

#include "hud_bridge.inc"

auto ResetOfflineDifficultyToP1() noexcept -> bool {
    if (!Settings.battleNetSimulationEnabled) return true;
    auto* const setting = RealGetOfflineDifficultySetting();
    if (!setting) {
        Context->LogError(
            "PlayerX Scaling Tweaks: Offline Difficulty setting was unavailable after the Battle.net simulation patches; Loader rollback required.");
        return false;
    }
    RealSetOfflineDifficultyRange(setting, 1, 1);
    RealSetPlayerCount(setting, 1);
    return true;
}

auto Status(
        D2R::Game::Client*,
        const D2RL::ConsoleCommandContext* command,
        void*) noexcept -> D2RL::ConsoleCommandResult {
    const auto snapshot = LiveSettings.Read();
    const auto& settings = *snapshot;
    if (!command || !command->plugin) {
        return D2RL::ConsoleCommandResult::Failed;
    }
    char message[1024]{};
    const auto writeBaseStatus = [&](const char* suffix) {
        return std::snprintf(
            message, sizeof(message),
        "PlayerX Scaling Tweaks 1.3.2+v141.1: active=%s; source=%s; players=%d..%d; start=%d; hotkeys=%zu; life=%s/%d; xp=%s/%d; offense=%s/%d; nodrop=%s; nodrop-min=%d; config=%s%s",
            Operational.load(std::memory_order_acquire) ? "true" : "false",
            settings.battleNetSimulationEnabled ? "battle-net-simulation" : "native-command",
            settings.minimumScalingPlayers, settings.maximumCommandPlayers,
            settings.startGamePlayers, settings.hotkeys.size(),
            settings.monsterLife.enabled ? "scale" : "baseline",
            settings.monsterLife.maximumPlayers,
            settings.monsterExperience.enabled ? "scale" : "baseline",
            settings.monsterExperience.maximumPlayers,
            settings.monsterOffense.enabled ? "scale" : "baseline",
            settings.monsterOffense.maximumPlayers,
            IsNoDropPartySimulationEnabled(settings)
                ? "nearby-party-simulation" : "native",
            settings.noDrop.minimumEffectivePlayers, LoadedConfigPath.c_str(), suffix);
    };
    const auto length = writeBaseStatus(
        settings.showUsageCounters ? "; counters=" : ".");
    if (settings.showUsageCounters && length > 0
            && static_cast<std::size_t>(length) < sizeof(message)) {
        std::snprintf(
            message + length, sizeof(message) - static_cast<std::size_t>(length),
            "%llu/%llu/%llu/%llu.",
            static_cast<unsigned long long>(
                CommandClamps.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(
                BonusAdjustments.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(
                OffenseAdjustments.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(
                NoDropAdjustments.load(std::memory_order_relaxed)));
    }
    command->plugin->WriteConsoleMessage(message);
    return D2RL::ConsoleCommandResult::Handled;
}

bool ReadSettingsDocument(std::string& document) {
    return menu::ReadFileDocument(SelectedConfigPath, document);
}
bool WriteSettingsDocument(const std::string& expected, const std::string& updated) {
    return menu::SaveFileDocument(SelectedConfigPath, expected, updated);
}
#include "settings_menu_callbacks.inc"

void ResetState() noexcept {
    Operational.store(false, std::memory_order_release);
    Stats = nullptr;
    StatReadFailures.store(0, std::memory_order_relaxed);
    OffenseCheckLines.store(0, std::memory_order_relaxed);
    NoDropCheckLines.store(0, std::memory_order_relaxed);
    LifeCheckLines.store(0, std::memory_order_relaxed);
    CommandClamps.store(0, std::memory_order_relaxed);
    BonusAdjustments.store(0, std::memory_order_relaxed);
    OffenseAdjustments.store(0, std::memory_order_relaxed);
    NoDropAdjustments.store(0, std::memory_order_relaxed);
    HasRequestedPlayers = false;
}

} // namespace

extern "C" std::int32_t __fastcall PlayerXPlayersAtoi(
        const char* text) noexcept {
    return HookPlayersAtoi(text);
}

extern "C" void __fastcall PlayerXPlayersApply(
        void* session, std::int32_t nativeCount) noexcept {
    HookSetPlayerCount(session, nativeCount);
}

extern "C" std::int32_t __fastcall PlayerXMonsterOffense(
        void* monster, std::int32_t statId, std::int32_t layer) noexcept {
    return HookMonsterOffensePlayerCount(monster, statId, layer);
}

extern "C" std::int32_t __fastcall PlayerXNoDropCount(
        void* game, std::int32_t* nearbyPartySlot) noexcept {
    return HookNoDropPlayerCount(game, nearbyPartySlot);
}

extern "C" std::int32_t __fastcall PlayerXNoDropCap(
        void* monster, std::int32_t statId, std::int32_t layer,
        const std::int32_t* effectiveNoDropSlot) noexcept {
    return HookNoDropMonsterCap(
        monster, statId, layer, effectiveNoDropSlot);
}

D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept
        -> const D2RL::PluginInfo* {
    return &Info;
}

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(
        const D2RL::PluginContext* context) noexcept -> bool {
    if (!D2RL::HasContext(context)
            || context->apiVersion != D2RL_PLUGIN_API_VERSION) {
        return false;
    }
    Context = context;
    Base = context->exeBase;
    ResetState();
    if (!Base || !LoadConfig()) return false;
    try { LiveSettings.Initialize(Settings); }
    catch (...) { context->LogError("PlayerX: configuration snapshot allocation failed."); return false; }

    if (!context->RegisterConsoleCommand(
            "playerx-scaling-tweaks", Status,
            "Show the active player-count floors and scaling caps.")) {
        context->LogWarn(
            "PlayerX Scaling Tweaks: optional status command was not registered.");
    }
    if (!Settings.enabled) {
        StartSettingsMenu();
        context->LogInfo(
            "PlayerX Scaling Tweaks 1.3.2+v141.1 by RuffnecKk loaded disabled; no hook was installed.");
        return true;
    }
    if (!AcquireOwnership() || !ValidateNativeFingerprint()) {
        ReleaseOwnership();
        return false;
    }

    RealPlayersAtoi = At<PlayersAtoiFn>(native::PlayersAtoiRva);
    RealSetPlayerCount = At<SetPlayerCountFn>(native::SetPlayerCountRva);
    RealSetOfflineDifficultyRange = At<SetOfflineDifficultyRangeFn>(
        native::SetOfflineDifficultyRangeRva);
    RealGetOfflineDifficultySetting = At<GetOfflineDifficultySettingFn>(
        native::OfflineDifficultySecondaryGetterRva);
    RealGetPlayerCount = At<GetPlayerCountFn>(native::GetPlayerCountRva);
    RealGetCommandMode = At<GetCommandModeFn>(native::PlayersCommandModeRva);
    RealCommitPlayersCommand = At<CommitPlayersCommandFn>(native::PlayersCommandCommitRva);
    if (!Controls.Start(context, Settings, CanApplyPlayerControl, ApplyPlayerControl)
            || !InstallHooks()
            || !ResetOfflineDifficultyToP1()) {
        Controls.Stop();
        ReleaseOwnership();
        return false;
    }

    Operational.store(true, std::memory_order_release);
    StartSettingsMenu();
    StartHud();
    char message[768]{};
    const auto* build = D2RL::GetBuildName(context);
    std::snprintf(
        message, sizeof(message),
        "PlayerX Scaling Tweaks 1.3.2+v141.1 by RuffnecKk active; features admitted: players-command, monster-life/xp scaling, monster-offense scaling, NoDrop cap; stats=StatService; build-name=%s is diagnostic only; source=%s; players=%d..%d; HP cap=%d; XP cap=%d; offense cap=%d; NoDrop=%s; NoDrop minimum=%d; installation=%s; TOML=%s.",
        build && build[0] != '\0' ? build : "<unavailable>",
        Settings.battleNetSimulationEnabled ? "battle-net-simulation" : "native-command",
        Settings.minimumScalingPlayers, Settings.maximumCommandPlayers,
        Settings.monsterLife.maximumPlayers,
        Settings.monsterExperience.maximumPlayers,
        Settings.monsterOffense.maximumPlayers,
        IsNoDropPartySimulationEnabled(Settings)
            ? "nearby-party-simulation" : "native",
        Settings.noDrop.minimumEffectivePlayers,
        context->loadScope == D2RL::LoadScope::Mod ? "mod-local" : "global",
        LoadedConfigPath.c_str());
    context->LogInfo(message);
    return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
    Operational.store(false, std::memory_order_release);
    HudSlider.Stop();
    HudThreads = nullptr;
    SettingsMenu.Stop();
    Operational.store(false, std::memory_order_release);
    Controls.Stop();
    RealGetCommandMode = nullptr;
    RealCommitPlayersCommand = nullptr;
    RealPlayersAtoi = nullptr;
    RealSetPlayerCount = nullptr;
    RealSetOfflineDifficultyRange = nullptr;
    RealGetOfflineDifficultySetting = nullptr;
    RealGetPlayerCountBonus = nullptr;
    Stats = nullptr;
    StatReadFailures.store(0, std::memory_order_relaxed);
    OffenseCheckLines.store(0, std::memory_order_relaxed);
    NoDropCheckLines.store(0, std::memory_order_relaxed);
    LifeCheckLines.store(0, std::memory_order_relaxed);
    RealGetPlayerCount = nullptr;
    ReleaseOwnership();
    Context = nullptr;
    Base = 0;
    gPlayerXPlayersAtoiContinuation = nullptr;
    gPlayerXPlayersApplyContinuation = nullptr;
    gPlayerXMonsterOffenseContinuation = nullptr;
    gPlayerXNoDropCountContinuation = nullptr;
    gPlayerXNoDropCapContinuation = nullptr;
}
