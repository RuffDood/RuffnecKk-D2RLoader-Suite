#include <D2RLPlugin/api.h>

#include "native_witnesses.hpp"
#include "waypoint_store.hpp"
#include "waypoint_profile.hpp"

#include <toml++/toml.hpp>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string_view>

namespace {
using namespace shared_waypoints;
namespace n = shared_waypoints::native;

using Operate = int(__fastcall*)(void*, int) noexcept;
using Lookup = int(__fastcall*)(std::uint8_t, int, std::uint16_t*);
using GetClient = void*(__fastcall*)(void*);

constexpr std::array<int, 41> levelForSlot{
    1, 3, 4, 5, 6, 27, 29, 32, 35,
    40, 48, 42, 57, 43, 44, 52, 74, 46,
    75, 76, 77, 78, 79, 80, 81, 83, 101,
    103, 106, 107,
    109, 111, 112, 113, 115, 123, 117, 118, 129,
    39, 138,
};
#ifdef SHARED_WAYPOINTS_GENERAL
constexpr auto vanillaLevels = std::span(levelForSlot).first<vanillaSlotCount>();
#endif
const D2RL::DataTableServiceV1* dataTables{};
constexpr std::uint32_t hookLength = 17;
constexpr std::uintptr_t maskTable = 0x2389010;
constexpr std::uint16_t waypointRecordVersion = 0x102;
constexpr std::uint8_t offlineGameMode = 3;
constexpr std::uint8_t modernWaypointBank = 3;

const D2RL::PluginContext* context{};
std::filesystem::path profile;
Operate original{};
std::atomic_bool active{};
std::atomic_uint diagnosticInteractions{};

void trace(bool enabled, const char* stage, unsigned first = 0, unsigned second = 0,
           unsigned third = 0, unsigned fourth = 0) noexcept
{
    if (!enabled) return;
    char message[192]{};
    std::snprintf(message, sizeof(message), "Shared Waypoints diagnostic: %s [%u, %u, %u, %u]",
                  stage, first, second, third, fourth);
    context->LogInfo(message);
}

// Check lines for qualification (#86). Each is a plain info or warning line, independent of the diagnostic budget.
const char* layoutName(WaypointLayout layout) noexcept
{
    return layout == WaypointLayout::vanilla ? "Vanilla39" : "Reimagined41";
}

void announceLayout(WaypointLayout layout) noexcept
{
    static std::atomic_bool announced[2]{};
    if (announced[static_cast<std::size_t>(layout)].exchange(true)) return;
    char message[256]{};
    if (layout == WaypointLayout::reimagined) {
        std::snprintf(message, sizeof(message),
            "Shared Waypoints layout verified: %s, 41 slots, Cow Level slot 39 in the Act IV menu, "
            "Forsaken Labyrinth slot 40 in the Act V menu, ledger %s",
            layoutName(layout), ledgerFileName(layout).c_str());
    } else {
        std::snprintf(message, sizeof(message),
            "Shared Waypoints layout verified: %s, 39 slots, no Cow Level or Forsaken Labyrinth entry, "
            "ledger %s", layoutName(layout), ledgerFileName(layout).c_str());
    }
    context->LogInfo(message);
}

void warnSharingDisabled(unsigned bank) noexcept
{
    static std::atomic_uint warned{};
    if (warned.fetch_add(1, std::memory_order_relaxed) >= 3) return;
    char message[192]{};
    std::snprintf(message, sizeof(message),
        "Shared Waypoints sharing disabled: the compiled waypoint layout is not verified (bank %u); "
        "the game handles this waypoint interaction normally", bank);
    context->LogWarn(message);
}

void reportMerge(WaypointLayout layout, CharacterMode mode, Difficulty difficulty, WaypointMask before,
                 WaypointMask after, WaypointMask pool, WaypointMask supportedSlots) noexcept
{
    const auto withheld = pool & ~after & supportedSlots;
    static std::atomic<WaypointMask> lastWithheld{};
    const bool changedWithheld = lastWithheld.exchange(withheld, std::memory_order_relaxed) != withheld;
    if (before == after && !changedWithheld) return;
    char message[256]{};
    std::snprintf(message, sizeof(message),
        "Shared Waypoints merge [layout=%s mode=%u difficulty=%u]: inherited %d waypoint(s), "
        "recipient 0x%llX -> 0x%llX, withheld from ledger 0x%llX",
        layoutName(layout), static_cast<unsigned>(mode), static_cast<unsigned>(difficulty),
        static_cast<int>(std::popcount(after & ~before)),
        static_cast<unsigned long long>(before), static_cast<unsigned long long>(after),
        static_cast<unsigned long long>(withheld));
    context->LogInfo(message);
}

template <typename T>
T field(const void* address, std::size_t offset) noexcept
{
    T value{};
    std::memcpy(&value, static_cast<const std::byte*>(address) + offset, sizeof(value));
    return value;
}

bool mappingMatches(std::uint8_t bank, std::span<const int> levelIds, bool diagnostic) noexcept
{
    const auto lookup = reinterpret_cast<Lookup>(context->exeBase + n::lookupRva);
    const auto* const table = reinterpret_cast<const void*>(context->exeBase + maskTable);
    for (std::uint16_t slot = 0; slot < levelIds.size(); ++slot) {
        std::uint16_t mapped{};
        const auto found = lookup(bank, levelIds[slot], &mapped);
        const auto word = field<std::uint16_t>(table, slot * 4);
        const auto bit = field<std::uint16_t>(table, slot * 4 + 2);
        if (!found || mapped != slot || word != slot / 16 + 1 || bit != (1u << (slot % 16))) {
            trace(diagnostic, "mapping rejected (slot, mapped slot, word, bit)", slot, mapped, word, bit);
            return false;
        }
    }
    return true;
}

std::optional<WaypointLayout> verifiedLayout(std::uint8_t bank, bool diagnostic) noexcept
{
    using namespace D2RL::DataTables;
    const auto activeBank = static_cast<Bank>(bank);
    TableView menu{.structSize = TableViewSize};
    TableView levels{.structSize = TableViewSize};
    TableView levelDefs{.structSize = TableViewSize};
    const auto menuResult = dataTables->getTable(context, activeBank, TableId::ActInfo, &menu);
    const auto levelsResult = dataTables->getTable(context, activeBank, TableId::Levels, &levels);
    const auto defsResult = dataTables->getTable(context, activeBank, TableId::LevelDefs, &levelDefs);
    if (menuResult != Result::Success || levelsResult != Result::Success || defsResult != Result::Success) {
        trace(diagnostic, "compiled tables unavailable (bank, ActInfo, Levels, LevelDefs)", bank,
              static_cast<unsigned>(menuResult), static_cast<unsigned>(levelsResult),
              static_cast<unsigned>(defsResult));
        return std::nullopt;
    }
#ifdef SHARED_WAYPOINTS_GENERAL
    if (verifyWaypointLayout(menu, levels, levelDefs, vanillaLevels, vanillaMenu)) {
        if (mappingMatches(bank, vanillaLevels, diagnostic)) return WaypointLayout::vanilla;
        return std::nullopt;
    }
#endif
    if (verifyWaypointLayout(menu, levels, levelDefs, levelForSlot, reimaginedMenu)) {
        if (mappingMatches(bank, levelForSlot, diagnostic)) return WaypointLayout::reimagined;
        return std::nullopt;
    }
    trace(diagnostic, "compiled layout rejected (bank, ActInfo, Levels, LevelDefs row sizes)",
          bank, menu.rowSize, levels.rowSize, levelDefs.rowSize);
    return std::nullopt;
}

struct Interaction {
    void* flags{};
    CharacterMode mode{};
    Difficulty difficulty{};
    WaypointLayout layout{};
};

Interaction resolve(void* operation, bool diagnostic) noexcept
{
    if (!operation) {
        trace(diagnostic, "missing operation");
        return {};
    }
    const auto game = field<void*>(operation, 0);
    const auto object = field<void*>(operation, 8);
    const auto player = field<void*>(operation, 0x10);
    if (!game || !object || !player) {
        trace(diagnostic, "missing game, object or player", game != nullptr, object != nullptr, player != nullptr);
        return {};
    }
    const auto unitType = field<std::uint32_t>(player, 0);
    const auto gameMode = field<std::uint8_t>(game, 0x101);
    if (unitType != 0 || gameMode != offlineGameMode) {
        trace(diagnostic, "unit type or game mode rejected", unitType, gameMode);
        return {};
    }

    const auto difficulty = field<std::uint8_t>(game, 0x104);
    const auto bank = field<std::uint8_t>(game, 0x106);
#ifdef SHARED_WAYPOINTS_GENERAL
    const bool bankSupported = bank >= static_cast<unsigned>(D2RL::DataTables::Bank::Classic)
        && bank <= static_cast<unsigned>(D2RL::DataTables::Bank::Rotw);
#else
    const bool bankSupported = bank <= 1 || bank == modernWaypointBank;
#endif
    if (difficulty > 2 || !bankSupported) {
        trace(diagnostic, "difficulty or bank rejected", difficulty, bank);
        return {};
    }

    const auto getClient = reinterpret_cast<GetClient>(context->exeBase + n::getClientRva);
    const auto client = getClient(player);
    const auto data = field<void*>(player, 0x10);
    if (!client || !data) {
        trace(diagnostic, "missing client or data", client != nullptr, data != nullptr);
        return {};
    }
    const auto status = field<std::uint16_t>(client, 0x0e);
    if (!sharesWaypoints(status)) {
        trace(diagnostic, "dead Hardcore status rejected", status);
        return {};
    }

    const auto flags = field<void*>(data, 0x58 + difficulty * sizeof(void*));
    const auto version = flags ? field<std::uint16_t>(flags, 0) : 0;
    if (!flags || version != waypointRecordVersion) {
        trace(diagnostic, "record missing or version rejected", flags != nullptr, version);
        return {};
    }
    const auto layout = verifiedLayout(bank, diagnostic);
    if (!layout) {
        warnSharingDisabled(bank);
        return {};
    }
    announceLayout(*layout);

    return {flags, (status & hardcoreStatus) ? CharacterMode::hardcore : CharacterMode::softcore,
            static_cast<Difficulty>(difficulty), *layout};
}

int __fastcall operate(void* operation, int argument) noexcept
{
    if (!active.load(std::memory_order_acquire)) return original(operation, argument);
    const auto diagnostic = diagnosticInteractions.fetch_add(1, std::memory_order_relaxed) < 8;
    trace(diagnostic, "waypoint callback entered");
    const auto interaction = resolve(operation, diagnostic);
    if (!interaction.flags) return original(operation, argument);

    const auto initial = field<WaypointMask>(interaction.flags, 2);
    const auto vanilla = interaction.layout == WaypointLayout::vanilla;
    const auto supportedSlots = vanilla ? vanillaSlots : reimaginedSlots;
    auto applied = initial;
    try {
        trace(diagnostic, "opening ledger (mode, difficulty)", static_cast<unsigned>(interaction.mode),
              static_cast<unsigned>(interaction.difficulty));
        const auto eligible = vanilla ? vanillaEligible(initial)
            : reimaginedEligible(initial) & ~reimaginedUnverifiedInheritance;
        WaypointMask pool{};
        if (const auto merged = mergePersistent(profile, interaction.layout, interaction.mode, interaction.difficulty,
                                                initial, eligible, &pool)) {
            applied = *merged;
            reportMerge(interaction.layout, interaction.mode, interaction.difficulty, initial, applied, pool,
                        supportedSlots);
            trace(diagnostic, "ledger accepted (inherited flags)", applied != initial);
            if (applied != initial) {
                std::memcpy(static_cast<std::byte*>(interaction.flags) + 2, &applied, 6);
            }
        } else {
            trace(diagnostic, "ledger declined the transaction");
        }
    } catch (...) {
        context->LogWarn("Shared Waypoints could not read the profile ledger.");
    }

    const int result = original(operation, argument);
    if (result != 0) {
        try {
            const auto current = field<WaypointMask>(interaction.flags, 2);
            if ((current & ~applied & supportedSlots) != 0) {
                const auto recorded = mergePersistent(profile, interaction.layout, interaction.mode,
                                                      interaction.difficulty, current, 0);
                trace(diagnostic, "discovery transaction (accepted)", recorded.has_value());
            }
        } catch (...) {
            context->LogWarn("Shared Waypoints could not record the discovery.");
        }
    }
    return result;
}

bool fingerprint(const D2RL::PluginContext* ctx) noexcept
{
    const auto match = [ctx](std::uint64_t rva, const auto& bytes) {
        return ctx->CheckExpectedBytes(rva, bytes.data(), static_cast<std::uint32_t>(bytes.size()));
    };
    if (!match(n::actInfoWaypointDescriptorRva, n::actInfoWaypointDescriptor)
        || !match(n::actInfoRowStrideRva, n::actInfoRowStride)
        || !match(n::levelDefsQuestDescriptorsRva, n::levelDefsQuestDescriptors)
        || !match(n::levelDefsRowStrideRva, n::levelDefsRowStride)
        || !match(n::levelsRowStrideRva, n::levelsRowStride)) return false;
    return match(n::operateRva, n::operateBytes) && match(n::getPlayerDataRva, n::getPlayerDataBytes)
        && match(n::getClientRva, n::getClientBytes) && match(n::lookupRva, n::lookupBytes)
        && match(n::maskLayoutRva, n::maskLayoutBytes) && match(n::singlePlayerRva, n::singlePlayerBytes)
        && match(n::clientStatusRva, n::clientStatusBytes) && match(n::loadStatusRva, n::loadStatusBytes)
        && match(n::serializeRva, n::serializeBytes);

}

bool permitsSaveArguments(const wchar_t* commandLine)
{
    int count{};
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> args(
        CommandLineToArgvW(commandLine, &count), LocalFree);
    if (!args) return false;
    for (int i = 1; i < count; ++i) {
        const std::wstring_view arg(args.get()[i]);
        if (arg.size() >= 5 && (arg.front() == L'-' || arg.front() == L'/')
            && _wcsnicmp(arg.data() + 1, L"save", 4) == 0) return false;
    }
    return true;
}

bool permitsConfiguredSaveArguments(const std::filesystem::path& config)
{
    std::error_code error;
    if (!std::filesystem::exists(config, error)) return !error;
    if (std::filesystem::file_size(config, error) > 1024 * 1024 || error) return false;
    std::ifstream input(config, std::ios::binary);
    if (!input) return false;
    const auto table = toml::parse(input);
    const auto arguments = table["d2rloader"]["launch_arguments"];
    if (!arguments) return true;
    const auto value = arguments.value<std::string>();
    if (!value || value->find('\0') != value->npos) return false;
    if (value->empty()) return true;
    const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value->data(),
                                             static_cast<int>(value->size()), nullptr, 0);
    if (length <= 0) return false;
    std::wstring commandLine = L"D2RLoader.exe ";
    const auto offset = commandLine.size();
    commandLine.resize(offset + length);
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value->data(),
                                 static_cast<int>(value->size()), commandLine.data() + offset, length) == length
        && permitsSaveArguments(commandLine.c_str());
}

#ifndef SHARED_WAYPOINTS_GENERAL
// The dedicated build accepts MyReimagined and toolkit slot save folders.
// Each folder keeps its own ledger.
bool isMyReimaginedSaveFolder(std::wstring_view name) noexcept
{
    constexpr std::wstring_view base = L"MyReimagined";
    constexpr std::wstring_view slotSuffix = L"-s";
    if (name.size() < base.size() || _wcsnicmp(name.data(), base.data(), base.size()) != 0) return false;
    const auto rest = name.substr(base.size());
    if (rest.empty()) return true;
    if (rest.size() <= slotSuffix.size() || _wcsnicmp(rest.data(), slotSuffix.data(), slotSuffix.size()) != 0)
        return false;
    const auto digits = rest.substr(slotSuffix.size());
    return std::all_of(digits.begin(), digits.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; });
}
#endif

std::filesystem::path resolveModSaveFolder(const std::filesystem::path& root,
                                           const std::filesystem::path& directory)
{
    const auto mod = directory.lexically_normal();
    const auto modRoot = mod.has_filename() ? mod : mod.parent_path();
    const auto package = _wcsicmp(modRoot.extension().c_str(), L".mpq") == 0
        ? modRoot : modRoot / (modRoot.filename().wstring() + L".mpq");
    const auto resolved = resolveSaveFolder(root, package);
#ifndef SHARED_WAYPOINTS_GENERAL
    if (!isMyReimaginedSaveFolder(resolved.filename().wstring())) return {};
#endif
    return resolved;
}

std::filesystem::path resolveProfile(const D2RL::PluginContext* ctx)
{
    if (!permitsSaveArguments(GetCommandLineW())) return {};
    std::wstring executable(32768, L'\0');
    const auto count = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!count || count >= executable.size()) return {};
    executable.resize(count);
    const auto config = std::filesystem::path(executable).parent_path() / L"d2rloader/config/d2rloader.toml";
    if (!permitsConfiguredSaveArguments(config)) return {};
    PWSTR directory{};
    if (FAILED(SHGetKnownFolderPath(FOLDERID_SavedGames, 0, nullptr, &directory))) return {};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> savedGames(directory, CoTaskMemFree);
    const auto root = std::filesystem::path(savedGames.get()) / L"Diablo II Resurrected";
#ifdef SHARED_WAYPOINTS_GENERAL
    if (!ctx->activeMod || !*ctx->activeMod) return resolveSaveFolder(root, {});
#endif
    if (!ctx->modDirectory || !*ctx->modDirectory) return {};
    return resolveModSaveFolder(root, ctx->modDirectory);
}
} // namespace

D2RL_PLUGIN_EXPORT const D2RL::PluginInfo* __cdecl D2RLoaderGetPluginInfo() noexcept
{
    static const D2RL::PluginInfo info{
        sizeof(D2RL::PluginInfo), D2RL_PLUGIN_API_VERSION, "ruffneckk-shared-waypoints",
        "Shared Waypoints", SHARED_WAYPOINTS_VERSION, "RuffnecKk",
#ifdef SHARED_WAYPOINTS_GENERAL
        "Shares discovered waypoints between offline characters with a verified waypoint layout.",
#else
        "Shares discovered waypoints between offline MyReimagined characters.",
#endif
        D2RL::PluginFlags::Server | D2RL::PluginFlags::NativeHooks, {}};
    return &info;
}

D2RL_PLUGIN_EXPORT bool __cdecl D2RLoaderLoadPlugin(const D2RL::PluginContext* ctx) noexcept
{
    if (!ctx || !ctx->GetApi() || active.load(std::memory_order_relaxed)) return false;
#ifndef SHARED_WAYPOINTS_GENERAL
    if (!ctx->activeMod || _stricmp(ctx->activeMod, "MyReimagined") != 0) return false;
#endif
    try {
        if (!fingerprint(ctx)) {
            ctx->LogError("Shared Waypoints found an unsupported native waypoint path.");
            return false;
        }
        profile = resolveProfile(ctx);
        if (profile.empty()) {
#ifdef SHARED_WAYPOINTS_GENERAL
            ctx->LogWarn("Shared Waypoints could not verify the offline save folder.");
#else
            ctx->LogError("Shared Waypoints requires the MyReimagined save profile.");
#endif
            return false;
        }
        if (ctx->QueryService(D2RL::ServiceId::DataTable, D2RL::DataTableServiceV1Version, &dataTables)
                != D2RL::ServiceQueryResult::Success
            || !D2RL::HasDataTableServiceV1Field(dataTables, D2RL::DataTableServiceV1RequiredSize)
            || !dataTables->getTable) {
            ctx->LogWarn("Shared Waypoints could not access the active compiled tables.");
            return false;
        }
        context = ctx;
        if (!ctx->InstallInlineHook(n::operateRva, n::operateBytes.data(), hookLength,
                                    operate, &original) || !original) {
            ctx->LogError("Shared Waypoints could not install the waypoint interaction hook.");
            return false;
        }
        active.store(true, std::memory_order_release);
        ctx->LogInfo("Shared Waypoints will verify the active compiled layout on offline waypoint interactions.");
        return true;
    } catch (...) {
        ctx->LogError("Shared Waypoints failed to initialize.");
        return false;
    }
}

D2RL_PLUGIN_EXPORT void __cdecl D2RLoaderUnloadPlugin() noexcept
{
    active.store(false, std::memory_order_release);
}
