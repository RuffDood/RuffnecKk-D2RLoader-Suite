#include "seed_selector/map_seed_selector.hpp"
#include "game_sites.hpp"
#include "reveal_engine.hpp"
#include "local_provider_windows.hpp"

#include "external_label_provider.hpp"
#include "gps_collision_foreign_neighbour_policy.hpp"
#if RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
#include "gps_collision_attempt_tracker.hpp"
#endif
#include "gps_collision_artifact.hpp"
#include "gps_collision_probe.hpp"

#include <D2RLPlugin/api.h>
#include <D2RLPlugin/core_exports.h>

#include <windows.h>

#include <RuffnecKk/seh_call.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace RuffnecKk::MapSense {
namespace {

const std::uintptr_t& GetLocalDataContextRva = GameSites::Rva(GameSites::Table::GetLocalDataContext);
const std::uintptr_t& GetLocalPlayerRva = GameSites::Rva(GameSites::Table::GetLocalPlayer);
const std::uintptr_t& InitLevelRva = GameSites::Rva(GameSites::Table::InitLevel);
const std::uintptr_t& GetLevelRva = GameSites::Rva(GameSites::Table::GetLevel);
const std::uintptr_t& CreateActiveRoomRva = GameSites::Rva(GameSites::Table::CreateActiveRoom);
const std::uintptr_t& BuildNearRoomLinksRva = GameSites::Rva(GameSites::Table::BuildNearRoomLinks);
const std::uintptr_t& AddPresetUnitsRva = GameSites::Rva(GameSites::Table::AddPresetUnits);
const std::uintptr_t& InitializeStaticRoomRva = GameSites::Rva(GameSites::Table::InitializeStaticRoom);
const std::uintptr_t& AddStaticRoomTilesRva = GameSites::Rva(GameSites::Table::AddStaticRoomTiles);
const std::uintptr_t& LoadRoomTileLibrariesRva = GameSites::Rva(GameSites::Table::LoadRoomTileLibraries);
const std::uintptr_t& ReleaseStaticRoomRva = GameSites::Rva(GameSites::Table::ReleaseStaticRoom);
const std::uintptr_t& PathGetRoomRva = GameSites::Rva(GameSites::Table::PathGetRoom);
const std::uintptr_t& StandardAutomapCallbackRva = GameSites::Rva(GameSites::Table::StandardAutomapCallback);
const std::uintptr_t& GetLevelDefRecordRva = GameSites::Rva(GameSites::Table::GetLevelDefRecord);
const std::uintptr_t& CurrentAutomapLayerOwnerRva = GameSites::Rva(GameSites::Table::CurrentAutomapLayerOwner);
const std::uintptr_t& InsertAutomapCellRva = GameSites::Rva(GameSites::Table::InsertAutomapCell);
const std::uintptr_t& FindAutomapCellRva = GameSites::Rva(GameSites::Table::FindAutomapCell);

constexpr std::size_t UnitTypeOffset = 0x00;
constexpr std::size_t UnitDynamicPathOffset = 0x38;
constexpr std::size_t ActiveRoomDrlgRoomOffset = 0x18;
constexpr std::size_t ActiveRoomCollisionGridOffset = 0x38;
constexpr std::size_t DrlgRoomActiveRoomOffset = 0x58;
constexpr std::size_t DrlgRoomTileXOffset = 0x60;
constexpr std::size_t DrlgRoomTileYOffset = 0x64;
constexpr std::size_t DrlgRoomWidthOffset = 0x68;
constexpr std::size_t DrlgRoomHeightOffset = 0x6C;
constexpr std::size_t DrlgRoomLevelOffset = 0x90;
constexpr std::size_t LevelFirstRoomOffset = 0x10;
constexpr std::size_t LevelDrlgOffset = 0x1C8;
constexpr std::size_t LevelIdOffset = 0x1F8;
constexpr std::size_t CollisionGridCellsOffset = 0x20;
constexpr std::size_t RoomNextOffset = 0x48;
constexpr std::size_t RoomNearCountOffset = 0x18;
constexpr std::size_t RoomFlagsOffset = 0x50;
constexpr std::size_t RoomActiveRoomOffset = 0x58;
constexpr std::size_t RoomTypeOffset = 0x74;
constexpr std::size_t RoomPresetUnitOffset = 0x98;
constexpr std::size_t DrlgDifficultyOffset = 0x830;
constexpr std::size_t DrlgAutomapCallbackOffset = 0x838;
constexpr std::size_t DrlgMapSeedOffset = 0x840;
constexpr std::size_t DrlgStartSeedOffset = 0x860;
constexpr std::uint32_t MaximumRoomsPerLevel = 4096;
constexpr std::size_t LevelDefAutomapLayerOffset = 0x08U;
constexpr std::size_t AutomapLayerIdOffset = 0x00U;
constexpr std::size_t AutomapLayerFloorTreeOffset = 0x08U;
constexpr std::size_t AutomapLayerWallTreeOffset = 0x30U;
constexpr std::size_t AutomapCellTreeSizeOffset = 0x20U;
constexpr std::uint32_t MaximumNativeAtlasCellsPerPump = 16'384U;
constexpr std::size_t MaximumNativeAtlasWitnessesPerTree = 8U;
constexpr std::uint8_t MaximumNativeAtlasWitnessPasses = 3U;

using GetLocalDataContextFn = std::int32_t(__fastcall*)() noexcept;
using GetLocalPlayerFn = void*(__fastcall*)(std::int32_t) noexcept;
using InitLevelFn = void(__fastcall*)(std::uint8_t, void*);
using GetLevelFn = void*(__fastcall*)(std::uint8_t, void*, std::uint32_t);
using CreateActiveRoomFn = void*(__fastcall*)(std::uint8_t, void*);
using PrepareStaticRoomFn = void(__fastcall*)(std::uint8_t, void*);
using ReleaseStaticRoomFn = void(__fastcall*)(void*, std::int32_t);
using PathGetRoomFn = void*(__fastcall*)(void*) noexcept;
using RevealActiveRoomFn = void(__fastcall*)(void*);
using GetLevelDefRecordFn = void*(__fastcall*)(
    std::uint8_t,
    std::int32_t) noexcept;
struct NativeAutomapCellKey final {
    std::uint16_t tag{};
    std::int16_t frame{};
    std::int32_t x{};
    std::int32_t y{};
};

struct NativeAutomapInsertResult final {
    void* node{};
    std::uint8_t inserted{};
    std::array<std::uint8_t, 7U> reserved{};
};

struct NativeAutomapFindResult final {
    void* node{};
    void* insertionSlot{};
};

using FindAutomapCellFn = NativeAutomapFindResult*(__fastcall*)(
    void*,
    NativeAutomapFindResult*,
    const NativeAutomapCellKey*) noexcept;
using InsertAutomapCellFn = NativeAutomapInsertResult*(__fastcall*)(
    void*,
    NativeAutomapInsertResult*,
    const NativeAutomapCellKey*) noexcept;

struct NativeAtlasLevelWork final {
    std::size_t geometryLevelIndex{};
    std::int32_t levelId{UnknownRevealLevelId};
    std::int32_t nativeLayer{-1};
    std::uint32_t nextCell{};
};

struct NativeAtlasPublicationState final {
    std::uint64_t sessionGeneration{};
    std::uint32_t seed{};
    std::uint8_t difficulty{};
    std::uint8_t act{};
    std::uint64_t geometryDigest{};
    std::shared_ptr<const ExternalAtlasGeometrySnapshot> snapshot{};
    std::vector<NativeAutomapLevelLayer> catalogLevels{};
    std::vector<NativeAtlasLevelWork> levels{};
    std::vector<std::int32_t> readyLayers{};
    std::size_t levelIndex{};
    std::size_t layerEndIndex{};
    std::int32_t activeLayer{-1};
    std::int32_t failedLayer{-1};
    std::array<NativeAutomapCellKey,
        MaximumNativeAtlasWitnessesPerTree> floorWitnesses{};
    std::array<NativeAutomapCellKey,
        MaximumNativeAtlasWitnessesPerTree> wallWitnesses{};
    std::size_t floorWitnessCount{};
    std::size_t wallWitnessCount{};
    std::uint8_t witnessPasses{};
    bool active{};
    bool waitingForOwner{};
    bool awaitingWitness{};
    bool failed{};
};

static_assert(sizeof(NativeAutomapCellKey) == 12U);
static_assert(offsetof(NativeAutomapCellKey, frame) == 0x02U);
static_assert(offsetof(NativeAutomapCellKey, x) == 0x04U);
static_assert(offsetof(NativeAutomapCellKey, y) == 0x08U);
static_assert(sizeof(NativeAutomapInsertResult) == 16U);
static_assert(sizeof(NativeAutomapFindResult) == 16U);
static_assert(std::is_standard_layout_v<NativeAutomapCellKey>);
static_assert(std::is_trivially_copyable_v<NativeAutomapCellKey>);

const D2RL::PluginContext* Context{};
std::uint8_t* Base{};
#if RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
std::atomic_uint64_t GpsProbeSessionGeneration{};
std::mutex GpsProbeAttemptMutex;
GpsCollisionProbeAttemptTracker GpsProbeAttemptedLevels;
struct GpsProbeIdentityContext final {
    std::uint64_t generation{};
    void* drlg{};
    void* level{};
};
#endif
GetLocalDataContextFn GetLocalDataContext{};
GetLocalPlayerFn GetLocalPlayer{};
InitLevelFn InitLevel{};
InitLevelFn OriginalInitLevel{};
GetLevelFn GetLevel{};
CreateActiveRoomFn CreateActiveRoom{};
PrepareStaticRoomFn BuildNearRoomLinks{};
PrepareStaticRoomFn AddPresetUnits{};
PrepareStaticRoomFn InitializeStaticRoom{};
PrepareStaticRoomFn AddStaticRoomTiles{};
PrepareStaticRoomFn LoadRoomTileLibraries{};
ReleaseStaticRoomFn ReleaseStaticRoom{};
PathGetRoomFn PathGetRoom{};
GetLevelDefRecordFn GetLevelDefRecord{};
FindAutomapCellFn FindAutomapCell{};
InsertAutomapCellFn InsertAutomapCell{};
D2RL::CoreExports::IsInGameFn IsInGame{};
D2RL::CoreExports::ExecuteConsoleCommandFn ExecuteConsoleCommand{};

// The reveal engine's capabilities, each on only when its game code was found (game_sites.cpp):
// Active = the level view and the level-init hook; RoomsActive = room materialization;
// AtlasActive = automap layer publication (and a known seed initializer); BridgeActive = the
// D2RCore console command used by Reveal Act.
std::atomic_bool Active{};
std::atomic_bool RoomsActive{};
std::atomic_bool AtlasActive{};
std::atomic_bool BridgeActive{};

[[nodiscard]] auto RoomsReady() noexcept -> bool {
    return Active.load(std::memory_order_acquire) && RoomsActive.load(std::memory_order_acquire);
}

[[nodiscard]] auto AtlasReady() noexcept -> bool {
    return Active.load(std::memory_order_acquire) && AtlasActive.load(std::memory_order_acquire);
}

[[nodiscard]] auto RevealMapReady() noexcept -> bool {
    return RoomsReady() && AtlasActive.load(std::memory_order_acquire);
}
std::atomic_bool RevealAllArmed{};
void* ActiveClientDrlg{};
std::uint8_t ActiveClientDataContext{};
std::atomic_flag ClientDrlgLock = ATOMIC_FLAG_INIT;
std::atomic_uint64_t LevelsRevealed{};
std::atomic_uint64_t RoomsRevealed{};
std::atomic_uint64_t RevealFailures{};
std::atomic_uint64_t TraversalLimits{};
std::atomic_uint64_t StaticRoomCandidates{};
std::atomic_uint64_t StaticRoomsMaterialized{};
std::atomic_uint64_t StaticRoomsReleased{};
std::atomic_uint64_t StaticRoomFailures{};
std::atomic<RevealLevelInitializedCallback> LevelInitializedCallback{};
std::atomic<void*> LevelInitializedUserData{};

std::mutex NativeAtlasMutex;
NativeAtlasPublicationState NativeAtlasPublication{};
std::atomic<std::shared_ptr<const NativeAutomapLayerCatalog>>
    PublishedNativeLayerCatalog{};
std::atomic_uint64_t NativeAtlasesAccepted{};
std::atomic_uint64_t NativeAtlasesCompleted{};
std::atomic_uint64_t NativeLayerCatalogsPublished{};
std::atomic_uint64_t NativeCellsAttempted{};
std::atomic_uint64_t NativeCellsInserted{};
std::atomic_uint64_t NativeDuplicateCells{};
std::atomic_uint64_t NativeAtlasFailures{};
std::atomic_uint64_t NativePendingCells{};
std::atomic_uint64_t NativeOwnerPending{};
std::atomic_uint64_t NativeOwnerMismatches{};
std::atomic_uint64_t NativeWitnessPasses{};
std::atomic_uint64_t NativeWitnessFailures{};
std::atomic_uint64_t NativeLayerTransitions{};
std::atomic_uint64_t NativeMaximumFloorTreeCells{};
std::atomic_uint64_t NativeMaximumWallTreeCells{};

auto ResolveCoreBridge() noexcept -> bool {
    const HMODULE core = GetModuleHandleA(D2RL::CoreExports::CoreDllName);
    if (core == nullptr) return false;
    IsInGame = reinterpret_cast<D2RL::CoreExports::IsInGameFn>(
        GetProcAddress(core, D2RL::CoreExports::IsInGameInfo.name));
    ExecuteConsoleCommand =
        reinterpret_cast<D2RL::CoreExports::ExecuteConsoleCommandFn>(
            GetProcAddress(
                core,
                D2RL::CoreExports::ExecuteConsoleCommandInfo.name));
    return IsInGame != nullptr && ExecuteConsoleCommand != nullptr;
}

auto SubmitNativeActReveal() noexcept -> bool {
    return IsInGame != nullptr && IsInGame()
        && ExecuteConsoleCommand != nullptr
        && ExecuteConsoleCommand("revealmap");
}

class ClientDrlgLockGuard {
public:
    ClientDrlgLockGuard() noexcept {
        while (ClientDrlgLock.test_and_set(std::memory_order_acquire)) {
        }
    }
    ~ClientDrlgLockGuard() {
        ClientDrlgLock.clear(std::memory_order_release);
    }

    ClientDrlgLockGuard(const ClientDrlgLockGuard&) = delete;
    auto operator=(const ClientDrlgLockGuard&) -> ClientDrlgLockGuard& = delete;
};

void SnapshotClientDrlg(
        std::uint8_t& dataContext,
        std::uint8_t*& drlg) noexcept {
    ClientDrlgLockGuard lock;
    dataContext = ActiveClientDataContext;
    drlg = static_cast<std::uint8_t*>(ActiveClientDrlg);
}

void StoreClientDrlg(
        std::uint8_t dataContext,
        void* drlg) noexcept {
    ClientDrlgLockGuard lock;
    ActiveClientDataContext = dataContext;
    ActiveClientDrlg = drlg;
}

template <typename Function>
auto At(std::uintptr_t rva) noexcept -> Function {
    // rva 0: the site was not found (game_sites.cpp); never a pointer into the image header.
    return rva == 0 ? nullptr : reinterpret_cast<Function>(Base + rva);
}

[[nodiscard]] auto ResolveNativeAutomapLayer(
        std::uint8_t dataContext,
        std::int32_t levelId,
        std::int32_t& output) noexcept -> bool {
    output = -1;
    if (GetLevelDefRecord == nullptr || levelId <= 0) return false;
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            auto* const record = static_cast<const std::uint8_t*>(
                GetLevelDefRecord(dataContext, levelId));
            if (record == nullptr) { sehResult = false; return; }
            const auto layer = *reinterpret_cast<const std::int32_t*>(
                record + LevelDefAutomapLayerOffset);
            if (layer < 0) { sehResult = false; return; }
            output = layer;
            { sehResult = true; return; }
        })) {
        output = -1;
        return false;
    }
    return sehResult;
}

[[nodiscard]] auto BuildNativeLabelLayers(
        const ExternalAtlasGeometrySnapshot& snapshot,
        const ClientLevelView& current,
        std::vector<NativeAutomapLevelLayer>& levels) -> bool {
    levels.reserve(
        snapshot.visibleLevelIds.size());
    for (const auto levelId : snapshot.visibleLevelIds) {
        std::int32_t nativeLayer{};
        if (levelId <= 0 || !ResolveNativeAutomapLayer(
                current.dataContext, levelId, nativeLayer)) {
            const bool required = levelId == current.levelId
                || std::find_if(
                    snapshot.geometry->levels.begin(),
                    snapshot.geometry->levels.end(),
                    [levelId](
                            const ExternalAtlasGeometryLevel& level)
                            noexcept {
                        return level.levelId == levelId;
                    }) != snapshot.geometry->levels.end();
            if (!required) continue;
            return false;
        }
        levels.push_back({
            .levelId = levelId,
            .layer = nativeLayer,
        });
    }
    std::sort(
        levels.begin(),
        levels.end(),
        [](const NativeAutomapLevelLayer& left,
                const NativeAutomapLevelLayer& right) noexcept {
            return left.levelId < right.levelId;
        });
    return std::adjacent_find(
            levels.begin(),
            levels.end(),
            [](const NativeAutomapLevelLayer& left,
                    const NativeAutomapLevelLayer& right) noexcept {
                return left.levelId == right.levelId;
            }) == levels.end();
}

[[nodiscard]] auto RemainingNativeAtlasCellsLocked() noexcept
        -> std::uint64_t {
    if (NativeAtlasPublication.snapshot == nullptr
        || NativeAtlasPublication.snapshot->geometry == nullptr) {
        return 0U;
    }
    const auto& geometry = *NativeAtlasPublication.snapshot->geometry;
    std::uint64_t remaining{};
    const auto end = std::min(
        NativeAtlasPublication.layerEndIndex,
        NativeAtlasPublication.levels.size());
    for (std::size_t index = NativeAtlasPublication.levelIndex;
            index < end;
            ++index) {
        const auto& work = NativeAtlasPublication.levels[index];
        if (work.geometryLevelIndex >= geometry.levels.size()) return 0U;
        const auto& level = geometry.levels[work.geometryLevelIndex];
        const auto consumed = index == NativeAtlasPublication.levelIndex
            ? work.nextCell : 0U;
        if (consumed > level.cellCount) return 0U;
        remaining += static_cast<std::uint64_t>(level.cellCount - consumed);
    }
    return remaining;
}

[[nodiscard]] auto BuildNativeLayerCatalogLocked() noexcept
        -> std::shared_ptr<const NativeAutomapLayerCatalog> {
    if (NativeAtlasPublication.snapshot == nullptr
        || NativeAtlasPublication.snapshot->geometry == nullptr) {
        return {};
    }
    try {
        auto catalog = std::make_shared<NativeAutomapLayerCatalog>();
        catalog->sessionGeneration =
            NativeAtlasPublication.sessionGeneration;
        catalog->seed = NativeAtlasPublication.seed;
        catalog->difficulty = NativeAtlasPublication.difficulty;
        catalog->act = NativeAtlasPublication.act;
        catalog->geometryDigest = NativeAtlasPublication.geometryDigest;
        catalog->geometryScopeLevelId =
            NativeAtlasPublication.snapshot->geometry->scopeLevelId;
        catalog->levels.assign(
            NativeAtlasPublication.catalogLevels.begin(),
            NativeAtlasPublication.catalogLevels.end());
        catalog->readyLayers.assign(
            NativeAtlasPublication.readyLayers.begin(),
            NativeAtlasPublication.readyLayers.end());
        std::sort(catalog->readyLayers.begin(), catalog->readyLayers.end());
        catalog->readyLayers.erase(
            std::unique(
                catalog->readyLayers.begin(),
                catalog->readyLayers.end()),
            catalog->readyLayers.end());
        return catalog;
    } catch (...) {
        return {};
    }
}

[[nodiscard]] auto PublishNativeLayerCatalogLocked() noexcept -> bool {
    const auto catalog = BuildNativeLayerCatalogLocked();
    if (catalog == nullptr) return false;
    PublishedNativeLayerCatalog.store(catalog, std::memory_order_release);
    NativeLayerCatalogsPublished.fetch_add(1U, std::memory_order_relaxed);
    return true;
}

[[nodiscard]] auto SameNativeAtlasIdentityLocked(
        std::uint64_t sessionGeneration,
        const ExternalAtlasGeometrySnapshot& snapshot) noexcept -> bool {
    return NativeAtlasPublication.sessionGeneration == sessionGeneration
        && NativeAtlasPublication.seed == snapshot.seed
        && NativeAtlasPublication.difficulty == snapshot.difficulty
        && NativeAtlasPublication.act == snapshot.act
        && NativeAtlasPublication.snapshot != nullptr
        && NativeAtlasPublication.snapshot->geometry != nullptr
        && snapshot.geometry != nullptr
        && NativeAtlasPublication.snapshot->geometry->scopeLevelId
            == snapshot.geometry->scopeLevelId
        && NativeAtlasPublication.geometryDigest
            == snapshot.geometry->digest;
}

// MSVC does not permit SEH in a function that owns C++ objects requiring
// unwinding. Keep native fault containment in trivial leaf wrappers so the
// publisher can still use vectors and shared snapshots safely.
[[nodiscard]] auto TryAcquireCurrentNativeAutomapLayer(
        std::int32_t expectedLayer,
        void*& owner,
        std::int32_t& observedLayer) noexcept
        -> NativeAutomapActiveOwnerState {
    owner = nullptr;
    observedLayer = -1;
    NativeAutomapActiveOwnerState sehResult{};
    if (!RuffnecKk::SehCall([&] {
            if (Base == nullptr) {
                { sehResult = NativeAutomapActiveOwnerState::Mismatch; return; }
            }
            owner = *reinterpret_cast<void**>(
                Base + CurrentAutomapLayerOwnerRva);
            if (owner == nullptr) {
                { sehResult = NativeAutomapActiveOwnerState::Pending; return; }
            }
            if ((reinterpret_cast<std::uintptr_t>(owner)
                    & (alignof(void*) - 1U)) != 0U) {
                owner = nullptr;
                { sehResult = NativeAutomapActiveOwnerState::Mismatch; return; }
            }
            observedLayer = *reinterpret_cast<const std::int32_t*>(
                static_cast<const std::uint8_t*>(owner)
                    + AutomapLayerIdOffset);
            const auto state = ClassifyNativeAutomapActiveOwner(
                true,
                observedLayer,
                expectedLayer);
            if (state != NativeAutomapActiveOwnerState::Ready) owner = nullptr;
            { sehResult = state; return; }
        })) {
        owner = nullptr;
        observedLayer = -1;
        return NativeAutomapActiveOwnerState::Mismatch;
    }
    return sehResult;
}

[[nodiscard]] auto StartNativeLayerPublicationLocked(
        std::int32_t layer) noexcept -> bool {
    if (layer < 0 || (NativeAtlasPublication.failed
            && NativeAtlasPublication.failedLayer == layer)) {
        return false;
    }
    const auto first = std::lower_bound(
        NativeAtlasPublication.levels.begin(),
        NativeAtlasPublication.levels.end(),
        layer,
        [](const NativeAtlasLevelWork& work,
                std::int32_t requestedLayer) noexcept {
            return work.nativeLayer < requestedLayer;
        });
    if (first == NativeAtlasPublication.levels.end()
        || first->nativeLayer != layer) {
        return false;
    }
    const auto last = std::upper_bound(
        first,
        NativeAtlasPublication.levels.end(),
        layer,
        [](std::int32_t requestedLayer,
                const NativeAtlasLevelWork& work) noexcept {
            return requestedLayer < work.nativeLayer;
        });
    for (auto current = first; current != last; ++current) {
        current->nextCell = 0U;
    }
    if (NativeAtlasPublication.activeLayer >= 0
        && NativeAtlasPublication.activeLayer != layer) {
        NativeLayerTransitions.fetch_add(1U, std::memory_order_relaxed);
    }
    NativeAtlasPublication.levelIndex = static_cast<std::size_t>(
        std::distance(NativeAtlasPublication.levels.begin(), first));
    NativeAtlasPublication.layerEndIndex = static_cast<std::size_t>(
        std::distance(NativeAtlasPublication.levels.begin(), last));
    NativeAtlasPublication.activeLayer = layer;
    NativeAtlasPublication.failedLayer = -1;
    NativeAtlasPublication.floorWitnessCount = 0U;
    NativeAtlasPublication.wallWitnessCount = 0U;
    NativeAtlasPublication.witnessPasses = 0U;
    NativeAtlasPublication.active = true;
    NativeAtlasPublication.waitingForOwner = false;
    NativeAtlasPublication.awaitingWitness = false;
    NativeAtlasPublication.failed = false;
    NativePendingCells.store(
        RemainingNativeAtlasCellsLocked(),
        std::memory_order_relaxed);
    NativeAtlasesAccepted.fetch_add(1U, std::memory_order_relaxed);
    return true;
}

[[nodiscard]] auto NativeCatalogContainsLayerLocked(
        std::int32_t layer) noexcept -> bool {
    return layer >= 0 && std::find_if(
        NativeAtlasPublication.catalogLevels.begin(),
        NativeAtlasPublication.catalogLevels.end(),
        [layer](const NativeAutomapLevelLayer& entry) noexcept {
            return entry.layer == layer;
        }) != NativeAtlasPublication.catalogLevels.end();
}

[[nodiscard]] auto NativeGeometryContainsLayerLocked(
        std::int32_t layer) noexcept -> bool {
    return layer >= 0 && std::find_if(
        NativeAtlasPublication.levels.begin(),
        NativeAtlasPublication.levels.end(),
        [layer](const NativeAtlasLevelWork& work) noexcept {
            return work.nativeLayer == layer;
        }) != NativeAtlasPublication.levels.end();
}

[[nodiscard]] auto CompleteNativeLabelOnlyLayerLocked(
        std::int32_t layer) noexcept -> bool {
    if (!NativeCatalogContainsLayerLocked(layer)
        || NativeGeometryContainsLayerLocked(layer)) {
        return false;
    }
    try {
        NativeAtlasPublication.readyLayers.push_back(layer);
        std::sort(
            NativeAtlasPublication.readyLayers.begin(),
            NativeAtlasPublication.readyLayers.end());
        NativeAtlasPublication.readyLayers.erase(
            std::unique(
                NativeAtlasPublication.readyLayers.begin(),
                NativeAtlasPublication.readyLayers.end()),
            NativeAtlasPublication.readyLayers.end());
    } catch (...) {
        return false;
    }
    NativeAtlasPublication.active = false;
    NativeAtlasPublication.waitingForOwner = false;
    NativeAtlasPublication.awaitingWitness = false;
    NativeAtlasPublication.failed = false;
    NativeAtlasPublication.failedLayer = -1;
    NativeAtlasPublication.activeLayer = layer;
    NativePendingCells.store(0U, std::memory_order_relaxed);
    if (!PublishNativeLayerCatalogLocked()) return false;
    NativeAtlasesCompleted.fetch_add(1U, std::memory_order_relaxed);
    return true;
}

void FailNativeLayerPublicationLocked(std::int32_t layer) noexcept {
    NativeAtlasPublication.active = false;
    NativeAtlasPublication.waitingForOwner = false;
    NativeAtlasPublication.awaitingWitness = false;
    NativeAtlasPublication.failed = true;
    NativeAtlasPublication.failedLayer = layer;
    NativePendingCells.store(0U, std::memory_order_relaxed);
    NativeAtlasFailures.fetch_add(1U, std::memory_order_relaxed);
}

[[nodiscard]] auto TryInsertNativeAutomapCell(
        void* tree,
        NativeAutomapInsertResult& result,
        const NativeAutomapCellKey& key) noexcept -> bool {
    result = {};
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            { sehResult = InsertAutomapCell(tree, &result, &key) == &result
                && result.node != nullptr; return; }
        })) {
        result = {};
        return false;
    }
    return sehResult;
}

[[nodiscard]] auto TryFindNativeAutomapCell(
        void* tree,
        NativeAutomapFindResult& result,
        const NativeAutomapCellKey& key) noexcept -> bool {
    result = {};
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            { sehResult = FindAutomapCell != nullptr
                && FindAutomapCell(tree, &result, &key) == &result
                && result.node != nullptr
                && (result.insertionSlot == nullptr
                    || (reinterpret_cast<std::uintptr_t>(result.insertionSlot)
                        & (alignof(void*) - 1U)) == 0U); return; }
        })) {
        result = {};
        return false;
    }
    return sehResult;
}

[[nodiscard]] constexpr auto SameNativeAutomapCellKey(
        const NativeAutomapCellKey& left,
        const NativeAutomapCellKey& right) noexcept -> bool {
    return left.tag == right.tag && left.frame == right.frame
        && left.x == right.x && left.y == right.y;
}

void RememberNativeAtlasWitnessLocked(
        bool wallTree,
        const NativeAutomapCellKey& key) noexcept {
    auto& witnesses = wallTree
        ? NativeAtlasPublication.wallWitnesses
        : NativeAtlasPublication.floorWitnesses;
    auto& count = wallTree
        ? NativeAtlasPublication.wallWitnessCount
        : NativeAtlasPublication.floorWitnessCount;
    for (std::size_t index = 0U; index < count; ++index) {
        if (SameNativeAutomapCellKey(witnesses[index], key)) return;
    }
    if (count < witnesses.size()) witnesses[count++] = key;
}

[[nodiscard]] auto VerifyNativeAtlasWitnesses(
        void* tree,
        const NativeAutomapCellKey* witnesses,
        std::size_t count) noexcept -> bool {
    if (tree == nullptr || witnesses == nullptr) return count == 0U;
    for (std::size_t index = 0U; index < count; ++index) {
        NativeAutomapFindResult found{};
        if (!TryFindNativeAutomapCell(tree, found, witnesses[index])
            || found.insertionSlot != nullptr) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] auto TryReadNativeAutomapTreeCellCount(
        const void* tree,
        std::uint64_t& output) noexcept -> bool {
    output = 0U;
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            if (tree == nullptr) { sehResult = false; return; }
            output = *reinterpret_cast<const std::uint64_t*>(
                static_cast<const std::uint8_t*>(tree)
                    + AutomapCellTreeSizeOffset);
            { sehResult = true; return; }
        })) {
        output = 0U;
        return false;
    }
    return sehResult;
}

void RecordMaximumNativeTreeCellCount(
        std::atomic_uint64_t& maximum,
        std::uint64_t value) noexcept {
    auto observed = maximum.load(std::memory_order_relaxed);
    while (observed < value
        && !maximum.compare_exchange_weak(
            observed,
            value,
            std::memory_order_relaxed,
            std::memory_order_relaxed)) {
    }
}

[[nodiscard]] auto InsertNativeAtlasCellsLocked(
        const ClientLevelView& current,
        std::uint32_t maximumCells) noexcept
        -> NativeAutomapAtlasPublicationStatus {
    if (!NativeAtlasPublication.active
        || NativeAtlasPublication.snapshot == nullptr
        || NativeAtlasPublication.snapshot->geometry == nullptr
        || FindAutomapCell == nullptr || InsertAutomapCell == nullptr) {
        return NativeAutomapAtlasPublicationStatus::Unavailable;
    }
    const auto& geometry = *NativeAtlasPublication.snapshot->geometry;
    std::int32_t currentLayer{};
    if (current.mapSeed != NativeAtlasPublication.seed
        || current.difficulty != NativeAtlasPublication.difficulty
        || current.levelId <= 0
        || !ExternalAtlasGeometryScopeMatchesLevel(
            geometry.act,
            geometry.scopeLevelId,
            current.levelId)
        || !ResolveNativeAutomapLayer(
            current.dataContext, current.levelId, currentLayer)) {
        return NativeAutomapAtlasPublicationStatus::Stale;
    }
    if (currentLayer != NativeAtlasPublication.activeLayer) {
        return NativeAutomapAtlasPublicationStatus::Stale;
    }

    void* owner{};
    std::int32_t observedLayer{};
    const auto ownerState = TryAcquireCurrentNativeAutomapLayer(
        currentLayer,
        owner,
        observedLayer);
    if (NativeAutomapOwnerRequiresPulse(ownerState) || owner == nullptr) {
        (ownerState == NativeAutomapActiveOwnerState::Pending
                ? NativeOwnerPending
                : NativeOwnerMismatches)
            .fetch_add(1U, std::memory_order_relaxed);
        NativeAtlasPublication.active = false;
        NativeAtlasPublication.waitingForOwner = true;
        NativePendingCells.store(
            RemainingNativeAtlasCellsLocked(),
            std::memory_order_relaxed);
        return NativeAutomapAtlasPublicationStatus::WaitingForOwner;
    }

    auto* const ownerBytes = static_cast<std::uint8_t*>(owner);
    std::uint32_t attemptedThisPump{};
    while (NativeAtlasPublication.levelIndex
            < NativeAtlasPublication.layerEndIndex
        && attemptedThisPump < maximumCells) {
        auto& work = NativeAtlasPublication.levels[
            NativeAtlasPublication.levelIndex];
        if (work.nativeLayer != currentLayer
            || work.geometryLevelIndex >= geometry.levels.size()) {
            FailNativeLayerPublicationLocked(currentLayer);
            return NativeAutomapAtlasPublicationStatus::Failed;
        }
        const auto& level = geometry.levels[work.geometryLevelIndex];
        if (level.levelId != work.levelId
            || level.firstCell > geometry.cells.size()
            || level.cellCount > geometry.cells.size() - level.firstCell
            || work.nextCell > level.cellCount) {
            FailNativeLayerPublicationLocked(currentLayer);
            return NativeAutomapAtlasPublicationStatus::Failed;
        }
        while (work.nextCell < level.cellCount
            && attemptedThisPump < maximumCells) {
            const auto& cell = geometry.cells[
                static_cast<std::size_t>(level.firstCell) + work.nextCell];
            NativeAutomapCellKeyValue value{};
            if (!BuildNativeAutomapCellKeyValue(
                    cell.frame,
                    cell.tileX,
                    cell.tileY,
                    cell.raised,
                    value)) {
                FailNativeLayerPublicationLocked(currentLayer);
                return NativeAutomapAtlasPublicationStatus::Failed;
            }
            const NativeAutomapCellKey key{
                .tag = NativeAutomapSyntheticCellTag,
                .frame = value.frame,
                .x = value.x,
                .y = value.y,
            };
            auto* const tree = ownerBytes + (cell.wallTree
                ? AutomapLayerWallTreeOffset
                : AutomapLayerFloorTreeOffset);
            std::uint64_t countBefore{};
            if (!TryReadNativeAutomapTreeCellCount(tree, countBefore)) {
                FailNativeLayerPublicationLocked(currentLayer);
                return NativeAutomapAtlasPublicationStatus::Failed;
            }
            auto& totalMaximum = cell.wallTree
                ? NativeMaximumWallTreeCells
                : NativeMaximumFloorTreeCells;
            RecordMaximumNativeTreeCellCount(totalMaximum, countBefore);

            NativeAutomapFindResult found{};
            if (!TryFindNativeAutomapCell(tree, found, key)) {
                FailNativeLayerPublicationLocked(currentLayer);
                return NativeAutomapAtlasPublicationStatus::Failed;
            }

            bool inserted{};
            if (found.insertionSlot != nullptr) {
                NativeAutomapInsertResult result{};
                if (!TryInsertNativeAutomapCell(tree, result, key)
                    || result.inserted == 0U) {
                    FailNativeLayerPublicationLocked(currentLayer);
                    return NativeAutomapAtlasPublicationStatus::Failed;
                }
                std::uint64_t countAfter{};
                if (!TryReadNativeAutomapTreeCellCount(tree, countAfter)
                    || countAfter != countBefore + 1U) {
                    FailNativeLayerPublicationLocked(currentLayer);
                    return NativeAutomapAtlasPublicationStatus::Failed;
                }
                inserted = true;
                RecordMaximumNativeTreeCellCount(totalMaximum, countAfter);
            }
            RememberNativeAtlasWitnessLocked(cell.wallTree, key);
            ++work.nextCell;
            ++attemptedThisPump;
            NativeCellsAttempted.fetch_add(1U, std::memory_order_relaxed);
            if (inserted) {
                NativeCellsInserted.fetch_add(1U, std::memory_order_relaxed);
            } else {
                NativeDuplicateCells.fetch_add(1U, std::memory_order_relaxed);
            }
        }
        if (work.nextCell == level.cellCount) {
            ++NativeAtlasPublication.levelIndex;
        }
    }

    const auto remaining = RemainingNativeAtlasCellsLocked();
    NativePendingCells.store(remaining, std::memory_order_relaxed);
    if (NativeAtlasPublication.levelIndex
            >= NativeAtlasPublication.layerEndIndex) {
        if (NativeAtlasPublication.floorWitnessCount == 0U
            && NativeAtlasPublication.wallWitnessCount == 0U) {
            FailNativeLayerPublicationLocked(currentLayer);
            return NativeAutomapAtlasPublicationStatus::Failed;
        }
        NativeAtlasPublication.active = false;
        NativeAtlasPublication.waitingForOwner = false;
        NativeAtlasPublication.awaitingWitness = true;
        NativeAtlasPublication.witnessPasses = 0U;
        NativePendingCells.store(0U, std::memory_order_relaxed);
        return NativeAutomapAtlasPublicationStatus::AwaitingWitness;
    }
    return NativeAutomapAtlasPublicationStatus::InProgress;
}

auto RevealLevelUnchecked(
        std::uint8_t dataContext,
        void* level) noexcept -> bool {
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            if (level == nullptr || CreateActiveRoom == nullptr || Base == nullptr) {
                { sehResult = false; return; }
            }

            auto* const levelBytes = static_cast<std::uint8_t*>(level);
            auto* const drlg = *reinterpret_cast<std::uint8_t**>(
                levelBytes + LevelDrlgOffset);
            if (drlg == nullptr) { sehResult = false; return; }

            const auto callback = *reinterpret_cast<RevealActiveRoomFn*>(
                drlg + DrlgAutomapCallbackOffset);
            if (callback == nullptr) { sehResult = false; return; }
            if (reinterpret_cast<void*>(callback)
                != Base + StandardAutomapCallbackRva) {
                { sehResult = false; return; }
            }

            auto* room = *reinterpret_cast<std::uint8_t**>(
                levelBytes + LevelFirstRoomOffset);
            if (room == nullptr) { sehResult = false; return; }
            bool complete = true;
            std::uint32_t roomCount{};
            while (room != nullptr && roomCount < MaximumRoomsPerLevel) {
                if (void* const activeRoom = CreateActiveRoom(dataContext, room)) {
                    callback(activeRoom);
                    RoomsRevealed.fetch_add(1, std::memory_order_relaxed);
                } else {
                    complete = false;
                }
                room = *reinterpret_cast<std::uint8_t**>(room + RoomNextOffset);
                ++roomCount;
            }
            if (room != nullptr) {
                TraversalLimits.fetch_add(1, std::memory_order_relaxed);
                { sehResult = false; return; }
            }
            if (complete) {
                LevelsRevealed.fetch_add(1, std::memory_order_relaxed);
            }
            { sehResult = complete; return; }
        })) {
        return false;
    }
    return sehResult;
}

auto ResolveClientLevel(ClientLevelView& output) noexcept -> bool {
    std::uint8_t clientDataContext{};
    std::uint8_t* clientDrlg{};
    SnapshotClientDrlg(clientDataContext, clientDrlg);
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            if (GetLocalDataContext == nullptr || GetLocalPlayer == nullptr
                || PathGetRoom == nullptr || GetLevel == nullptr
                || InitLevel == nullptr || Base == nullptr) {
                { sehResult = false; return; }
            }

            const std::int32_t context = GetLocalDataContext();
            if (context < 0 || context >= 8) { sehResult = false; return; }
            auto* const player = static_cast<std::uint8_t*>(GetLocalPlayer(context));
            if (player == nullptr
                || *reinterpret_cast<std::uint32_t*>(player + UnitTypeOffset) != 0) {
                { sehResult = false; return; }
            }
            void* const path = *reinterpret_cast<void**>(
                player + UnitDynamicPathOffset);
            if (path == nullptr) { sehResult = false; return; }
            auto* const activeRoom = static_cast<std::uint8_t*>(PathGetRoom(path));
            if (activeRoom == nullptr) { sehResult = false; return; }
            auto* const drlgRoom = *reinterpret_cast<std::uint8_t**>(
                activeRoom + ActiveRoomDrlgRoomOffset);
            if (drlgRoom == nullptr) { sehResult = false; return; }
            auto* const serverLevel = *reinterpret_cast<std::uint8_t**>(
                drlgRoom + DrlgRoomLevelOffset);
            if (serverLevel == nullptr) { sehResult = false; return; }
            const auto currentLevelId = *reinterpret_cast<std::uint32_t*>(
                serverLevel + LevelIdOffset);

            if (clientDrlg == nullptr) { sehResult = false; return; }
            const auto callback = *reinterpret_cast<RevealActiveRoomFn*>(
                clientDrlg + DrlgAutomapCallbackOffset);
            if (reinterpret_cast<void*>(callback)
                != Base + StandardAutomapCallbackRva) {
                { sehResult = false; return; }
            }
            const auto difficulty = *reinterpret_cast<const std::uint8_t*>(
                clientDrlg + DrlgDifficultyOffset);
            if (difficulty > 2U) { sehResult = false; return; }
            const auto mapSeed = *reinterpret_cast<const std::uint32_t*>(
                clientDrlg + DrlgMapSeedOffset);
            const auto drlgStartSeed = *reinterpret_cast<const std::uint32_t*>(
                clientDrlg + DrlgStartSeedOffset);
            if (DeriveDrlgStartSeed(mapSeed) != drlgStartSeed) { sehResult = false; return; }

            auto* const currentLevel = static_cast<std::uint8_t*>(GetLevel(
                clientDataContext, clientDrlg, currentLevelId));
            if (currentLevel == nullptr) { sehResult = false; return; }
            if (*reinterpret_cast<void**>(
                    currentLevel + LevelFirstRoomOffset) == nullptr) {
                InitLevel(clientDataContext, currentLevel);
            }
            output = {
                .dataContext = clientDataContext,
                .difficulty = difficulty,
                .levelId = static_cast<std::int32_t>(currentLevelId),
                .mapSeed = mapSeed,
                .drlgStartSeed = drlgStartSeed,
                .activeRoom = activeRoom,
                .drlg = clientDrlg,
                .level = currentLevel,
            };
            { sehResult = true; return; }
        })) {
        return false;
    }
    return sehResult;
}

[[nodiscard]] auto CollectLevelActiveRooms(
        void* level,
        void** output,
        std::uint32_t capacity,
        std::uint32_t& count) noexcept -> bool {
    count = 0U;
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            if (level == nullptr || output == nullptr || capacity == 0U) { sehResult = false; return; }
            auto* room = *reinterpret_cast<std::uint8_t**>(
                static_cast<std::uint8_t*>(level) + LevelFirstRoomOffset);
            while (room != nullptr && count < capacity) {
                auto* const activeRoom = *reinterpret_cast<std::uint8_t**>(
                    room + RoomActiveRoomOffset);
                if (activeRoom == nullptr
                    || *reinterpret_cast<void**>(activeRoom + ActiveRoomDrlgRoomOffset)
                        != room
                    || *reinterpret_cast<void**>(room + DrlgRoomLevelOffset) != level) {
                    { sehResult = false; return; }
                }
                output[count++] = activeRoom;
                room = *reinterpret_cast<std::uint8_t**>(room + RoomNextOffset);
            }
            { sehResult = room == nullptr && count != 0U; return; }
        })) {
        count = 0U;
        return false;
    }
    return sehResult;
}

#if RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
[[nodiscard]] auto ReadGpsProbeIdentity(
        void* userData,
        GpsCollisionProbeIdentity& output) noexcept -> bool {
    if (userData == nullptr) return false;
    const auto& expected = *static_cast<const GpsProbeIdentityContext*>(userData);
    ClientLevelView current{};
    if (expected.generation == 0U
        || GpsProbeSessionGeneration.load(std::memory_order_acquire)
            != expected.generation
        || !ResolveClientLevel(current)
        || current.drlg != expected.drlg || current.level != expected.level) {
        return false;
    }
    output = {
        .sessionGeneration = expected.generation,
        .mapSeed = current.mapSeed,
        .difficulty = current.difficulty,
        .levelId = current.levelId,
    };
    return true;
}

// This is a fail-closed leaf read. The pointer chain and offsets are already
// governed by ResolveClientLevel and CollectLevelActiveRooms: ActiveRoom+0x18
// -> DrlgRoom, DrlgRoom+0x90 -> Level, Level+0x1C8 -> client DRLG, and
// Level+0x1F8 -> positive level id. Boundary rooms are admissible only when
// they share this capture's client DRLG but belong to another level.
[[nodiscard]] auto ValidateGpsProbeForeignNeighbour(
        void* userData,
        void* activeRoom,
        const GpsCollisionProbeIdentity& expected) noexcept -> bool {
    if (userData == nullptr || activeRoom == nullptr) return false;
    const auto& context = *static_cast<const GpsProbeIdentityContext*>(userData);
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            if (context.generation == 0U
                || context.generation != expected.sessionGeneration
                || context.drlg == nullptr || context.level == nullptr
                || GpsProbeSessionGeneration.load(std::memory_order_acquire)
                    != context.generation) {
                { sehResult = false; return; }
            }
            auto* const drlgRoom = *reinterpret_cast<std::uint8_t**>(
                static_cast<std::uint8_t*>(activeRoom) + ActiveRoomDrlgRoomOffset);
            if (drlgRoom == nullptr) { sehResult = false; return; }
            auto* const level = *reinterpret_cast<std::uint8_t**>(
                drlgRoom + DrlgRoomLevelOffset);
            auto* const collisionGrid = *reinterpret_cast<std::uint8_t**>(
                static_cast<std::uint8_t*>(activeRoom) + ActiveRoomCollisionGridOffset);
            GpsCollisionProbeForeignNeighbourView foreign{
                .activeRoom = activeRoom,
                .drlgRoom = drlgRoom,
                .drlgRoomActiveRoom = *reinterpret_cast<void**>(
                    drlgRoom + DrlgRoomActiveRoomOffset),
                .level = level,
                .owningDrlg = level == nullptr ? nullptr : *reinterpret_cast<void**>(
                    level + LevelDrlgOffset),
                .levelId = level == nullptr ? 0 : *reinterpret_cast<const std::int32_t*>(
                    level + LevelIdOffset),
                .roomTileX = *reinterpret_cast<const std::int32_t*>(
                    drlgRoom + DrlgRoomTileXOffset),
                .roomTileY = *reinterpret_cast<const std::int32_t*>(
                    drlgRoom + DrlgRoomTileYOffset),
                .roomWidth = *reinterpret_cast<const std::int32_t*>(
                    drlgRoom + DrlgRoomWidthOffset),
                .roomHeight = *reinterpret_cast<const std::int32_t*>(
                    drlgRoom + DrlgRoomHeightOffset),
                .collisionGrid = collisionGrid,
                .gridX = collisionGrid == nullptr ? 0 : *reinterpret_cast<const std::int32_t*>(
                    collisionGrid + 0x00U),
                .gridY = collisionGrid == nullptr ? 0 : *reinterpret_cast<const std::int32_t*>(
                    collisionGrid + 0x04U),
                .gridWidth = collisionGrid == nullptr ? 0 : *reinterpret_cast<const std::int32_t*>(
                    collisionGrid + 0x08U),
                .gridHeight = collisionGrid == nullptr ? 0 : *reinterpret_cast<const std::int32_t*>(
                    collisionGrid + 0x0CU),
                .gridCells = collisionGrid == nullptr ? nullptr
                    : *reinterpret_cast<const std::uint16_t* const*>(
                        collisionGrid + CollisionGridCellsOffset),
            };
            { sehResult = IsGpsCollisionProbeForeignNeighbourValid({
                .clientDrlg = context.drlg,
                .currentLevel = context.level,
                .currentLevelId = expected.levelId,
            }, foreign); return; }
        })) {
        return false;
    }
    return sehResult;
}
#endif

[[nodiscard]] auto ReserveGpsCollisionDiagnostic(
        const ClientLevelView& current,
        std::uint64_t& generation) noexcept -> bool {
#if RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
    generation = 0U;
    if (!IsGpsCollisionProbeActive()) return false;
    const auto observedGeneration = GpsProbeSessionGeneration.load(
        std::memory_order_acquire);
    {
        std::scoped_lock lock(GpsProbeAttemptMutex);
        if (!GpsProbeAttemptedLevels.ReserveFirstAttempt(
                observedGeneration, current.levelId)) {
            return false;
        }
    }
    generation = observedGeneration;
    return true;
#else
    (void)current;
    generation = 0U;
    return false;
#endif
}

void CaptureReservedGpsCollisionDiagnostic(
        const ClientLevelView& current,
        std::uint64_t generation) noexcept {
#if RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
    std::array<void*, MaximumRoomsPerLevel> rooms{};
    std::uint32_t roomCount{};
    if (!CollectLevelActiveRooms(
            current.level, rooms.data(), MaximumRoomsPerLevel, roomCount)) {
        if (Context != nullptr) {
            Context->LogWarn(
                "MapSense GPS collision diagnostic: the fully active room inventory was unavailable.");
        }
        return;
    }
    GpsCollisionProbeResult result;
    GpsProbeIdentityContext identityContext{
        generation, current.drlg, current.level};
    if (!RunGpsCollisionProbe(
            std::span<void* const>(rooms.data(), roomCount),
            GpsCollisionProbeLimits{},
            ReadGpsProbeIdentity,
            ValidateGpsProbeForeignNeighbour,
            &identityContext,
            result)) {
        if (Context != nullptr) {
            char message[192]{};
            std::snprintf(message, sizeof(message),
                "MapSense GPS collision diagnostic: shadow capture refused status=%u rooms=%u.",
                static_cast<unsigned>(result.status), roomCount);
            Context->LogWarn(message);
        }
        return;
    }
    result.artifact.session = "pid:" + std::to_string(GetCurrentProcessId())
        + ";generation:" + std::to_string(generation);
    std::filesystem::path path;
    if (!WriteGpsCollisionArtifact(result.artifact, path)) {
        if (Context != nullptr) {
            Context->LogWarn(
                "MapSense GPS collision diagnostic: the immutable MSNC artifact could not be created.");
        }
        return;
    }
    if (Context != nullptr) {
        const auto pathText = path.string();
        char message[1024]{};
        std::snprintf(message, sizeof(message),
            "MapSense GPS collision diagnostic: wrote %s.", pathText.c_str());
        Context->LogInfo(message);
    }
#else
    (void)current;
    (void)generation;
#endif
}

void TryCaptureGpsCollisionDiagnostic(const ClientLevelView& current) noexcept {
    std::uint64_t generation{};
    if (ReserveGpsCollisionDiagnostic(current, generation)) {
        CaptureReservedGpsCollisionDiagnostic(current, generation);
    }
}

auto ResolveClientLevelByIdUnchecked(
        const ClientLevelView& current,
        std::int32_t levelId,
        void*& outputLevel) noexcept -> bool {
    outputLevel = nullptr;
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            if (GetLevel == nullptr || InitLevel == nullptr
                || current.drlg == nullptr || levelId <= 0) {
                { sehResult = false; return; }
            }
            auto* const level = static_cast<std::uint8_t*>(GetLevel(
                current.dataContext,
                current.drlg,
                static_cast<std::uint32_t>(levelId)));
            if (level == nullptr
                || *reinterpret_cast<void**>(level + LevelDrlgOffset)
                    != current.drlg
                || *reinterpret_cast<const std::int32_t*>(level + LevelIdOffset)
                    != levelId) {
                { sehResult = false; return; }
            }
            if (*reinterpret_cast<void**>(level + LevelFirstRoomOffset) == nullptr) {
                InitLevel(current.dataContext, level);
            }
            if (*reinterpret_cast<void**>(level + LevelFirstRoomOffset) == nullptr) {
                { sehResult = false; return; }
            }
            outputLevel = level;
            { sehResult = true; return; }
        })) {
        return false;
    }
    return sehResult;
}

void CaptureClientDrlg(
        std::uint8_t dataContext,
        void* level) noexcept {
    void* capturedDrlg{};
    (void)RuffnecKk::SehCall([&] {
            auto* const levelBytes = static_cast<std::uint8_t*>(level);
            auto* const drlg = levelBytes
                ? *reinterpret_cast<std::uint8_t**>(
                    levelBytes + LevelDrlgOffset)
                : nullptr;
            const auto callback = drlg
                ? *reinterpret_cast<RevealActiveRoomFn*>(
                    drlg + DrlgAutomapCallbackOffset)
                : nullptr;
            if (reinterpret_cast<void*>(callback)
                == Base + StandardAutomapCallbackRva) {
                capturedDrlg = drlg;
            }
        });
    if (capturedDrlg != nullptr) {
        StoreClientDrlg(dataContext, capturedDrlg);
    }
}

__declspec(noinline) void __fastcall HookInitLevel(
        std::uint8_t dataContext,
        void* level) {
    const auto original = OriginalInitLevel;
    if (original == nullptr) return;
    original(dataContext, level);
    if (!Active.load(std::memory_order_acquire)) return;
    CaptureClientDrlg(dataContext, level);
    const auto callback = LevelInitializedCallback.load(
        std::memory_order_acquire);
    if (callback != nullptr) {
        callback(
            dataContext,
            level,
            LevelInitializedUserData.load(std::memory_order_acquire));
    }
}

// The automap publication also needs the DRLG seed initializer in a known state: MapSense's own
// seed hook, or the local map provider's.
auto SeedInitializerKnown() noexcept -> bool {
    return MapSeedSelector::OwnsSeedInitializer(Context->exeBase)
        || LocalProviderCompat::SeedSelector(Context->exeBase);
}

} // namespace

auto InitializeRevealEngine(
        const D2RL::PluginContext* context,
        bool diagnostics) noexcept -> bool {
    if (!D2RL::HasContext(context) || context->exeBase == 0) return false;
    Context = context;
    Base = reinterpret_cast<std::uint8_t*>(context->exeBase);
    (void)diagnostics;
    RevealAllArmed.store(false, std::memory_order_release);
    ResetRevealSession();
    // Each capability is on only when its game code was found (game_patterns.h features
    // level_view, rooms, atlas); a missing one leaves the others and the plugin working.
    const bool bridge = ResolveCoreBridge();
    if (!bridge) {
        Context->LogWarn(
            "MapSense: D2RCore public reveal command bridge is unavailable; Reveal Act stays off.");
    }
    bool level = GameSites::Ready(GameSites::Table::Feature_level_view);
    const bool rooms = GameSites::Ready(GameSites::Table::Feature_rooms);
    bool atlas = GameSites::Ready(GameSites::Table::Feature_atlas);
    if (atlas && !SeedInitializerKnown()) {
        Context->LogWarn(
            "MapSense: the DRLG seed initializer is neither MapSense's nor the local provider's; automap publication (Reveal Map, labels) stays off.");
        atlas = false;
    }

    GetLocalDataContext = At<GetLocalDataContextFn>(GetLocalDataContextRva);
    GetLocalPlayer = At<GetLocalPlayerFn>(GetLocalPlayerRva);
    InitLevel = At<InitLevelFn>(InitLevelRva);
    GetLevel = At<GetLevelFn>(GetLevelRva);
    CreateActiveRoom = At<CreateActiveRoomFn>(CreateActiveRoomRva);
    BuildNearRoomLinks = At<PrepareStaticRoomFn>(BuildNearRoomLinksRva);
    AddPresetUnits = At<PrepareStaticRoomFn>(AddPresetUnitsRva);
    InitializeStaticRoom = At<PrepareStaticRoomFn>(InitializeStaticRoomRva);
    AddStaticRoomTiles = At<PrepareStaticRoomFn>(AddStaticRoomTilesRva);
    LoadRoomTileLibraries = At<PrepareStaticRoomFn>(
        LoadRoomTileLibrariesRva);
    ReleaseStaticRoom = At<ReleaseStaticRoomFn>(ReleaseStaticRoomRva);
    PathGetRoom = At<PathGetRoomFn>(PathGetRoomRva);
    GetLevelDefRecord = At<GetLevelDefRecordFn>(GetLevelDefRecordRva);
    FindAutomapCell = At<FindAutomapCellFn>(FindAutomapCellRva);
    InsertAutomapCell = At<InsertAutomapCellFn>(InsertAutomapCellRva);
    ResetNativeAutomapAtlasPublication(0U);
    if (!InitializeGpsCollisionProbe(context)) {
        Context->LogWarn(
            "MapSense: GPS collision diagnostic native profile mismatch; the collision probe stays off.");
    }

    constexpr std::array<std::uint8_t, 14> hookExpected{
        0x48, 0x89, 0x6C, 0x24, 0x20, 0x56, 0x41,
        0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x20};
    if (level && !Context->InstallInlineHook(
            InitLevelRva,
            hookExpected.data(),
            static_cast<std::uint32_t>(hookExpected.size()),
            HookInitLevel,
            &OriginalInitLevel)) {
        Context->LogWarn(
            "MapSense: native level-initialization hook was refused; the level view stays off.");
        level = false;
    }

    BridgeActive.store(bridge, std::memory_order_release);
    RoomsActive.store(level && rooms, std::memory_order_release);
    AtlasActive.store(level && atlas, std::memory_order_release);
    Active.store(level, std::memory_order_release);
    char message[256]{};
    std::snprintf(message, sizeof(message),
        "MapSense: reveal engine: level view %s, room materialization %s, automap publication %s, Reveal Act command %s.",
        level ? "on" : "off", level && rooms ? "on" : "off", level && atlas ? "on" : "off",
        bridge ? "on" : "off");
    (level && rooms && atlas && bridge ? Context->LogInfo(message) : Context->LogWarn(message));
    return true;
}

void SetRevealLevelInitializedCallback(
        RevealLevelInitializedCallback callback,
        void* userData) noexcept {
    if (callback == nullptr) {
        LevelInitializedCallback.store(nullptr, std::memory_order_release);
        LevelInitializedUserData.store(nullptr, std::memory_order_release);
        return;
    }
    LevelInitializedUserData.store(userData, std::memory_order_release);
    LevelInitializedCallback.store(callback, std::memory_order_release);
}

void ShutdownRevealEngine() noexcept {
    Active.store(false, std::memory_order_release);
    RoomsActive.store(false, std::memory_order_release);
    AtlasActive.store(false, std::memory_order_release);
    BridgeActive.store(false, std::memory_order_release);
    ShutdownGpsCollisionProbe();
    SetRevealLevelInitializedCallback(nullptr, nullptr);
    RevealAllArmed.store(false, std::memory_order_release);
    ResetNativeAutomapAtlasPublication(0U);
    ResetRevealSession();
    // D2RLoader owns the inline hook and restores it after the plugin unload
    // callback. Keep the trampoline and native addresses valid until the DLL
    // is actually unmapped so an already-running hook can safely finish.
}

void BeginRevealSession() noexcept {
#if RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
    const auto generation = GpsProbeSessionGeneration.fetch_add(
        1U, std::memory_order_acq_rel) + 1U;
    {
        std::scoped_lock lock(GpsProbeAttemptMutex);
        GpsProbeAttemptedLevels.BeginSession(generation);
    }
    ResetGpsCollisionProbe();
#endif
    LevelsRevealed.store(0, std::memory_order_relaxed);
    RoomsRevealed.store(0, std::memory_order_relaxed);
    RevealFailures.store(0, std::memory_order_relaxed);
    TraversalLimits.store(0, std::memory_order_relaxed);
    StaticRoomCandidates.store(0U, std::memory_order_relaxed);
    StaticRoomsMaterialized.store(0U, std::memory_order_relaxed);
    StaticRoomsReleased.store(0U, std::memory_order_relaxed);
    StaticRoomFailures.store(0U, std::memory_order_relaxed);
    NativeAtlasesAccepted.store(0U, std::memory_order_relaxed);
    NativeAtlasesCompleted.store(0U, std::memory_order_relaxed);
    NativeLayerCatalogsPublished.store(0U, std::memory_order_relaxed);
    NativeCellsAttempted.store(0U, std::memory_order_relaxed);
    NativeCellsInserted.store(0U, std::memory_order_relaxed);
    NativeDuplicateCells.store(0U, std::memory_order_relaxed);
    NativeAtlasFailures.store(0U, std::memory_order_relaxed);
    NativePendingCells.store(0U, std::memory_order_relaxed);
    NativeOwnerPending.store(0U, std::memory_order_relaxed);
    NativeOwnerMismatches.store(0U, std::memory_order_relaxed);
    NativeLayerTransitions.store(0U, std::memory_order_relaxed);
    NativeMaximumFloorTreeCells.store(0U, std::memory_order_relaxed);
    NativeMaximumWallTreeCells.store(0U, std::memory_order_relaxed);
}

void ResetRevealSession() noexcept {
    BeginRevealSession();
    ClientDrlgLockGuard lock;
    ActiveClientDrlg = nullptr;
    ActiveClientDataContext = 0;
}

auto RevealCurrentZone() noexcept -> RevealOutcome {
    if (!RevealMapReady()) {
        return RevealOutcome::Unavailable;
    }
    ClientLevelView current{};
    if (ResolveClientLevel(current)
        && RevealLevelUnchecked(current.dataContext, current.level)) {
        TryCaptureGpsCollisionDiagnostic(current);
        return RevealOutcome::Complete;
    }
    RevealFailures.fetch_add(1, std::memory_order_relaxed);
    return RevealOutcome::Unavailable;
}

void CaptureGpsCollisionDiagnosticForRevealMap() noexcept {
#if RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
    if (!RoomsReady()
        || !IsGpsCollisionProbeActive()) {
        return;
    }
    ClientLevelView current{};
    std::uint64_t generation{};
    if (!ResolveClientLevel(current)
        || !ReserveGpsCollisionDiagnostic(current, generation)) {
        return;
    }
    if (RevealLevelUnchecked(current.dataContext, current.level)) {
        CaptureReservedGpsCollisionDiagnostic(current, generation);
    } else if (Context != nullptr) {
        Context->LogWarn(
            "MapSense GPS collision diagnostic: current-level activation failed; capture was not attempted.");
    }
#endif
}

auto ResolveCurrentClientLevelView(
        ClientLevelView& output) noexcept -> bool {
    output = {};
    if (!Active.load(std::memory_order_acquire)) return false;
    return ResolveClientLevel(output);
}

auto ResolveClientLevelById(
        const ClientLevelView& current,
        std::int32_t levelId,
        void*& outputLevel) noexcept -> bool {
    outputLevel = nullptr;
    if (!Active.load(std::memory_order_acquire)) return false;
    return ResolveClientLevelByIdUnchecked(current, levelId, outputLevel);
}

auto PublishNativeAutomapLabelLayers(
        const ExternalAtlasGeometrySnapshot& snapshot,
        const ClientLevelView& current,
        std::int32_t resolvedAct) noexcept -> bool {
    if (!AtlasReady()
        || snapshot.sessionGeneration == 0U || snapshot.geometry == nullptr
        || snapshot.seed != current.mapSeed || snapshot.difficulty != current.difficulty
        || snapshot.act != resolvedAct || snapshot.currentLevelId != current.levelId
        || snapshot.visibleLevelIds.empty()) {
        return false;
    }
    try {
        auto catalog = std::make_shared<NativeAutomapLayerCatalog>();
        catalog->sessionGeneration = snapshot.sessionGeneration;
        catalog->seed = snapshot.seed;
        catalog->difficulty = snapshot.difficulty;
        catalog->act = snapshot.act;
        catalog->geometryScopeLevelId = snapshot.geometry->scopeLevelId;
        catalog->geometryDigest = snapshot.geometry->digest;
        std::int32_t currentLayer{};
        if (!BuildNativeLabelLayers(snapshot, current, catalog->levels)
            || !FindNativeAutomapLayer(*catalog, current.levelId, currentLayer)) {
            return false;
        }
        PublishedNativeLayerCatalog.store(std::move(catalog), std::memory_order_release);
        NativeLayerCatalogsPublished.fetch_add(1U, std::memory_order_relaxed);
        return true;
    } catch (...) {
        return false;
    }
}

auto BeginNativeAutomapAtlasPublication(
        std::uint64_t sessionGeneration,
        std::shared_ptr<const ExternalAtlasGeometrySnapshot> snapshot,
        const ClientLevelView& current,
        std::int32_t resolvedAct) noexcept
        -> NativeAutomapAtlasPublicationStatus {
    if (!AtlasReady()
        || sessionGeneration == 0U || snapshot == nullptr
        || snapshot->geometry == nullptr
        || snapshot->sessionGeneration != sessionGeneration
        || snapshot->seed == 0U || snapshot->seed != current.mapSeed
        || snapshot->difficulty != current.difficulty
        || snapshot->act >= RevealPersistenceActCount
        || resolvedAct < 0
        || resolvedAct != snapshot->act
        || snapshot->geometry->seed != snapshot->seed
        || snapshot->geometry->difficulty != snapshot->difficulty
        || snapshot->geometry->act != snapshot->act
        || !ExternalAtlasGeometryScopeMatchesLevel(
            snapshot->geometry->act,
            snapshot->geometry->scopeLevelId,
            current.levelId)
        || snapshot->visibleLevelIds.empty()
        || !NativeAutomapGeometryIsPublishable(
            snapshot->geometry->scopeLevelId,
            snapshot->geometry->levels.size(),
            snapshot->geometry->cells.size())) {
        return NativeAutomapAtlasPublicationStatus::Unavailable;
    }

    std::int32_t currentLayer{};
    if (!ResolveNativeAutomapLayer(
            current.dataContext, current.levelId, currentLayer)) {
        NativeAtlasFailures.fetch_add(1U, std::memory_order_relaxed);
        return NativeAutomapAtlasPublicationStatus::Failed;
    }

    std::scoped_lock lock(NativeAtlasMutex);
    if (SameNativeAtlasIdentityLocked(sessionGeneration, *snapshot)) {
        const auto ready = std::lower_bound(
            NativeAtlasPublication.readyLayers.begin(),
            NativeAtlasPublication.readyLayers.end(),
            currentLayer);
        const bool layerReady = ready
                != NativeAtlasPublication.readyLayers.end()
            && *ready == currentLayer;
        if (NativeAutomapLayerCompletionIsReusable(
                layerReady,
                NativeAtlasPublication.activeLayer,
                currentLayer)) {
            return NativeAutomapAtlasPublicationStatus::Complete;
        }
        if (layerReady) {
            NativeAtlasPublication.readyLayers.erase(ready);
            if (!PublishNativeLayerCatalogLocked()) {
                FailNativeLayerPublicationLocked(currentLayer);
                return NativeAutomapAtlasPublicationStatus::Failed;
            }
        }
        if (NativeAtlasPublication.failed
            && NativeAtlasPublication.failedLayer == currentLayer) {
            return NativeAutomapAtlasPublicationStatus::Failed;
        }
        if (NativeAtlasPublication.awaitingWitness
            && NativeAtlasPublication.activeLayer == currentLayer) {
            return NativeAutomapAtlasPublicationStatus::AwaitingWitness;
        }
        if (NativeAtlasPublication.active
            && NativeAtlasPublication.activeLayer == currentLayer) {
            return NativeAutomapAtlasPublicationStatus::InProgress;
        }
        if (NativeAtlasPublication.waitingForOwner
            && NativeAtlasPublication.activeLayer == currentLayer) {
            return NativeAutomapAtlasPublicationStatus::WaitingForOwner;
        }
        if (!NativeGeometryContainsLayerLocked(currentLayer)) {
            return CompleteNativeLabelOnlyLayerLocked(currentLayer)
                ? NativeAutomapAtlasPublicationStatus::Complete
                : NativeAutomapAtlasPublicationStatus::Failed;
        }
        if (!StartNativeLayerPublicationLocked(currentLayer)) {
            FailNativeLayerPublicationLocked(currentLayer);
            return NativeAutomapAtlasPublicationStatus::Failed;
        }
        return NativeAutomapAtlasPublicationStatus::Accepted;
    }

    NativeAtlasPublicationState candidate{
        .sessionGeneration = sessionGeneration,
        .seed = snapshot->seed,
        .difficulty = snapshot->difficulty,
        .act = snapshot->act,
        .geometryDigest = snapshot->geometry->digest,
        .snapshot = std::move(snapshot),
    };

    try {
        if (!BuildNativeLabelLayers(*candidate.snapshot, current, candidate.catalogLevels)) {
            NativeAtlasFailures.fetch_add(1U, std::memory_order_relaxed);
            return NativeAutomapAtlasPublicationStatus::Failed;
        }
        candidate.levels.reserve(candidate.snapshot->geometry->levels.size());
        candidate.readyLayers.reserve(candidate.snapshot->geometry->levels.size());
        for (std::size_t index = 0U;
                index < candidate.snapshot->geometry->levels.size();
                ++index) {
            const auto& level = candidate.snapshot->geometry->levels[index];
            std::int32_t nativeLayer{};
            if (level.levelId <= 0
                || level.firstCell > candidate.snapshot->geometry->cells.size()
                || level.cellCount == 0U
                || level.cellCount > candidate.snapshot->geometry->cells.size()
                    - level.firstCell
                || !ResolveNativeAutomapLayer(
                    current.dataContext,
                    level.levelId,
                    nativeLayer)) {
                NativeAtlasFailures.fetch_add(
                    1U, std::memory_order_relaxed);
                return NativeAutomapAtlasPublicationStatus::Failed;
            }
            candidate.levels.push_back({
                .geometryLevelIndex = index,
                .levelId = level.levelId,
                .nativeLayer = nativeLayer,
            });
        }
        std::sort(
            candidate.levels.begin(),
            candidate.levels.end(),
            [](const NativeAtlasLevelWork& left,
                    const NativeAtlasLevelWork& right) noexcept {
                if (left.nativeLayer != right.nativeLayer) {
                    return left.nativeLayer < right.nativeLayer;
                }
                return left.levelId < right.levelId;
            });
    } catch (...) {
        NativeAtlasFailures.fetch_add(1U, std::memory_order_relaxed);
        return NativeAutomapAtlasPublicationStatus::Failed;
    }
    NativeAtlasPublication = std::move(candidate);
    if (!PublishNativeLayerCatalogLocked()) {
        NativeAtlasPublication = {};
        NativeAtlasFailures.fetch_add(1U, std::memory_order_relaxed);
        return NativeAutomapAtlasPublicationStatus::Failed;
    }
    if (!NativeGeometryContainsLayerLocked(currentLayer)) {
        return CompleteNativeLabelOnlyLayerLocked(currentLayer)
            ? NativeAutomapAtlasPublicationStatus::Complete
            : NativeAutomapAtlasPublicationStatus::Failed;
    }
    if (!StartNativeLayerPublicationLocked(currentLayer)) {
        FailNativeLayerPublicationLocked(currentLayer);
        return NativeAutomapAtlasPublicationStatus::Failed;
    }
    return NativeAutomapAtlasPublicationStatus::Accepted;
}

auto PumpNativeAutomapAtlasPublication(
        const ClientLevelView& current,
        std::uint32_t maximumCells) noexcept
        -> NativeAutomapAtlasPublicationStatus {
    if (!AtlasReady() || maximumCells == 0U) {
        return NativeAutomapAtlasPublicationStatus::Unavailable;
    }
    maximumCells = std::min(
        maximumCells, MaximumNativeAtlasCellsPerPump);
    std::scoped_lock lock(NativeAtlasMutex);
    return InsertNativeAtlasCellsLocked(current, maximumCells);
}

auto QueryNativeAutomapAtlasPublication(
        std::uint64_t sessionGeneration,
        const ClientLevelView& current,
        std::int32_t resolvedAct) noexcept
        -> NativeAutomapAtlasPublicationStatus {
    if (!AtlasReady()
        || sessionGeneration == 0U || current.levelId <= 0) {
        return NativeAutomapAtlasPublicationStatus::Unavailable;
    }
    std::int32_t currentLayer{};
    if (!ResolveNativeAutomapLayer(
            current.dataContext, current.levelId, currentLayer)) {
        return NativeAutomapAtlasPublicationStatus::Unavailable;
    }
    std::scoped_lock lock(NativeAtlasMutex);
    if (NativeAtlasPublication.sessionGeneration != sessionGeneration
        || NativeAtlasPublication.seed != current.mapSeed
        || NativeAtlasPublication.difficulty != current.difficulty
        || resolvedAct < 0
        || NativeAtlasPublication.act != resolvedAct
        || NativeAtlasPublication.snapshot == nullptr
        || NativeAtlasPublication.snapshot->geometry == nullptr
        || !ExternalAtlasGeometryScopeMatchesLevel(
            NativeAtlasPublication.act,
            NativeAtlasPublication.snapshot->geometry->scopeLevelId,
            current.levelId)) {
        return NativeAutomapAtlasPublicationStatus::Unavailable;
    }
    const bool layerReady = std::binary_search(
        NativeAtlasPublication.readyLayers.begin(),
        NativeAtlasPublication.readyLayers.end(),
        currentLayer);
    if (NativeAutomapLayerCompletionIsReusable(
            layerReady,
            NativeAtlasPublication.activeLayer,
            currentLayer)) {
        return NativeAutomapAtlasPublicationStatus::Complete;
    }
    if (layerReady) return NativeAutomapAtlasPublicationStatus::Stale;
    if (NativeAtlasPublication.failed
        && NativeAtlasPublication.failedLayer == currentLayer) {
        return NativeAutomapAtlasPublicationStatus::Failed;
    }
    if (NativeAtlasPublication.awaitingWitness
        && NativeAtlasPublication.activeLayer == currentLayer) {
        return NativeAutomapAtlasPublicationStatus::AwaitingWitness;
    }
    if (NativeAtlasPublication.active
        && NativeAtlasPublication.activeLayer == currentLayer) {
        return NativeAutomapAtlasPublicationStatus::InProgress;
    }
    if (NativeAtlasPublication.waitingForOwner
        && NativeAtlasPublication.activeLayer == currentLayer) {
        return NativeAutomapAtlasPublicationStatus::WaitingForOwner;
    }
    return NativeAutomapAtlasPublicationStatus::Stale;
}

auto TryWakeNativeAutomapAtlasPublication(
        std::uint64_t sessionGeneration,
        std::int32_t observedLevelId) noexcept -> bool {
    if (!AtlasReady()
        || sessionGeneration == 0U || observedLevelId <= 0) {
        return false;
    }
    std::scoped_lock lock(NativeAtlasMutex);
    if (NativeAtlasPublication.sessionGeneration != sessionGeneration
        || !NativeAtlasPublication.waitingForOwner
        || NativeAtlasPublication.active
        || NativeAtlasPublication.failed
        || NativeAtlasPublication.activeLayer < 0) {
        return false;
    }
    const auto observed = std::find_if(
        NativeAtlasPublication.levels.begin(),
        NativeAtlasPublication.levels.end(),
        [observedLevelId](const NativeAtlasLevelWork& work) noexcept {
            return work.levelId == observedLevelId;
        });
    if (observed == NativeAtlasPublication.levels.end()
        || observed->nativeLayer != NativeAtlasPublication.activeLayer) {
        return false;
    }
    NativeAtlasPublication.waitingForOwner = false;
    NativeAtlasPublication.active = true;
    return true;
}

auto ObserveNativeAutomapAtlasPublication(
        std::uint64_t sessionGeneration,
        std::int32_t observedLevelId) noexcept
        -> NativeAutomapAtlasPublicationStatus {
    if (!AtlasReady()
        || sessionGeneration == 0U || observedLevelId <= 0) {
        return NativeAutomapAtlasPublicationStatus::Unavailable;
    }
    std::scoped_lock lock(NativeAtlasMutex);
    if (NativeAtlasPublication.sessionGeneration != sessionGeneration
        || NativeAtlasPublication.snapshot == nullptr
        || !NativeAtlasPublication.awaitingWitness
        || NativeAtlasPublication.activeLayer < 0) {
        return NativeAutomapAtlasPublicationStatus::Unavailable;
    }
    const auto observed = std::find_if(
        NativeAtlasPublication.catalogLevels.begin(),
        NativeAtlasPublication.catalogLevels.end(),
        [observedLevelId](const NativeAutomapLevelLayer& level) noexcept {
            return level.levelId == observedLevelId;
        });
    if (observed == NativeAtlasPublication.catalogLevels.end()
        || observed->layer != NativeAtlasPublication.activeLayer) {
        return NativeAutomapAtlasPublicationStatus::WaitingForOwner;
    }

    void* owner{};
    std::int32_t observedLayer{};
    const auto ownerState = TryAcquireCurrentNativeAutomapLayer(
        NativeAtlasPublication.activeLayer,
        owner,
        observedLayer);
    if (NativeAutomapOwnerRequiresPulse(ownerState) || owner == nullptr) {
        (ownerState == NativeAutomapActiveOwnerState::Pending
                ? NativeOwnerPending
                : NativeOwnerMismatches)
            .fetch_add(1U, std::memory_order_relaxed);
        return NativeAutomapAtlasPublicationStatus::WaitingForOwner;
    }

    ++NativeAtlasPublication.witnessPasses;
    NativeWitnessPasses.fetch_add(1U, std::memory_order_relaxed);
    auto* const ownerBytes = static_cast<std::uint8_t*>(owner);
    const bool floorReady = VerifyNativeAtlasWitnesses(
        ownerBytes + AutomapLayerFloorTreeOffset,
        NativeAtlasPublication.floorWitnesses.data(),
        NativeAtlasPublication.floorWitnessCount);
    const bool wallReady = VerifyNativeAtlasWitnesses(
        ownerBytes + AutomapLayerWallTreeOffset,
        NativeAtlasPublication.wallWitnesses.data(),
        NativeAtlasPublication.wallWitnessCount);
    if (!floorReady || !wallReady) {
        if (NativeAtlasPublication.witnessPasses
            < MaximumNativeAtlasWitnessPasses) {
            return NativeAutomapAtlasPublicationStatus::AwaitingWitness;
        }
        NativeWitnessFailures.fetch_add(1U, std::memory_order_relaxed);
        FailNativeLayerPublicationLocked(
            NativeAtlasPublication.activeLayer);
        return NativeAutomapAtlasPublicationStatus::Failed;
    }

    const auto completedLayer = NativeAtlasPublication.activeLayer;
    try {
        NativeAtlasPublication.readyLayers.push_back(completedLayer);
        std::sort(
            NativeAtlasPublication.readyLayers.begin(),
            NativeAtlasPublication.readyLayers.end());
        NativeAtlasPublication.readyLayers.erase(
            std::unique(
                NativeAtlasPublication.readyLayers.begin(),
                NativeAtlasPublication.readyLayers.end()),
            NativeAtlasPublication.readyLayers.end());
    } catch (...) {
        FailNativeLayerPublicationLocked(completedLayer);
        return NativeAutomapAtlasPublicationStatus::Failed;
    }
    NativeAtlasPublication.active = false;
    NativeAtlasPublication.waitingForOwner = false;
    NativeAtlasPublication.awaitingWitness = false;
    NativeAtlasPublication.failed = false;
    NativeAtlasPublication.failedLayer = -1;
    NativePendingCells.store(0U, std::memory_order_relaxed);
    if (!PublishNativeLayerCatalogLocked()) {
        const auto ready = std::lower_bound(
            NativeAtlasPublication.readyLayers.begin(),
            NativeAtlasPublication.readyLayers.end(),
            completedLayer);
        if (ready != NativeAtlasPublication.readyLayers.end()
            && *ready == completedLayer) {
            NativeAtlasPublication.readyLayers.erase(ready);
        }
        FailNativeLayerPublicationLocked(completedLayer);
        return NativeAutomapAtlasPublicationStatus::Failed;
    }
    NativeAtlasesCompleted.fetch_add(1U, std::memory_order_relaxed);
    return NativeAutomapAtlasPublicationStatus::Complete;
}

void ResetNativeAutomapAtlasPublication(
        std::uint64_t sessionGeneration) noexcept {
    std::scoped_lock lock(NativeAtlasMutex);
    NativeAtlasPublication = {
        .sessionGeneration = sessionGeneration,
    };
    PublishedNativeLayerCatalog.store(
        std::shared_ptr<const NativeAutomapLayerCatalog>{},
        std::memory_order_release);
    NativePendingCells.store(0U, std::memory_order_relaxed);
}

auto AcquireNativeAutomapLayerCatalog() noexcept
        -> std::shared_ptr<const NativeAutomapLayerCatalog> {
    return PublishedNativeLayerCatalog.load(std::memory_order_acquire);
}

auto GetNativeAutomapAtlasCounters() noexcept
        -> NativeAutomapAtlasCounters {
    return {
        .atlasesAccepted = NativeAtlasesAccepted.load(
            std::memory_order_relaxed),
        .atlasesCompleted = NativeAtlasesCompleted.load(
            std::memory_order_relaxed),
        .layerCatalogsPublished = NativeLayerCatalogsPublished.load(
            std::memory_order_relaxed),
        .cellsAttempted = NativeCellsAttempted.load(
            std::memory_order_relaxed),
        .cellsInserted = NativeCellsInserted.load(
            std::memory_order_relaxed),
        .duplicateCells = NativeDuplicateCells.load(
            std::memory_order_relaxed),
        .failures = NativeAtlasFailures.load(std::memory_order_relaxed),
        .pendingCells = NativePendingCells.load(std::memory_order_relaxed),
        .ownerPending = NativeOwnerPending.load(std::memory_order_relaxed),
        .ownerMismatches = NativeOwnerMismatches.load(
            std::memory_order_relaxed),
        .witnessPasses = NativeWitnessPasses.load(
            std::memory_order_relaxed),
        .witnessFailures = NativeWitnessFailures.load(
            std::memory_order_relaxed),
        .layerTransitions = NativeLayerTransitions.load(
            std::memory_order_relaxed),
        .maximumFloorTreeCells = NativeMaximumFloorTreeCells.load(
            std::memory_order_relaxed),
        .maximumWallTreeCells = NativeMaximumWallTreeCells.load(
            std::memory_order_relaxed),
    };
}

auto MaterializeClientRoom(
        std::uint8_t dataContext,
        void* drlgRoom) noexcept -> void* {
    if (!RoomsReady()
        || CreateActiveRoom == nullptr || drlgRoom == nullptr) {
        return nullptr;
    }
    void* sehResult{};
    if (!RuffnecKk::SehCall([&] {
            { sehResult = CreateActiveRoom(dataContext, drlgRoom); return; }
        })) {
        return nullptr;
    }
    return sehResult;
}

auto PrepareStaticClientRoom(
        std::uint8_t dataContext,
        void* drlgRoom,
        StaticClientRoomLease& lease) noexcept -> bool {
    lease = {};
    if (!RoomsReady()
        || dataContext >= 8U || drlgRoom == nullptr
        || BuildNearRoomLinks == nullptr || AddPresetUnits == nullptr
        || InitializeStaticRoom == nullptr || AddStaticRoomTiles == nullptr
        || LoadRoomTileLibraries == nullptr || ReleaseStaticRoom == nullptr) {
        StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    StaticRoomCandidates.fetch_add(1U, std::memory_order_relaxed);
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            auto* const room = static_cast<std::uint8_t*>(drlgRoom);
            auto flags = *reinterpret_cast<std::uint32_t*>(
                room + RoomFlagsOffset);
            if ((flags & (StaticPoiRoomWarpMask | StaticPoiRoomWaypointMask))
                    == 0U) {
                StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
                { sehResult = false; return; }
            }
            if (*reinterpret_cast<void**>(room + RoomActiveRoomOffset) != nullptr
                || (flags & StaticPoiRoomHasRoomMask) != 0U) {
                { sehResult = true; return; }
            }

            if ((flags & 0x01000000U) == 0U) {
                LoadRoomTileLibraries(dataContext, room);
            }
            flags = *reinterpret_cast<std::uint32_t*>(room + RoomFlagsOffset);
            if ((flags & 0x02000000U) == 0U
                && *reinterpret_cast<std::int32_t*>(room + RoomTypeOffset) == 2) {
                AddPresetUnits(dataContext, room);
            }
            flags = *reinterpret_cast<std::uint32_t*>(room + RoomFlagsOffset);
            if ((flags & StaticPoiRoomWarpMask) == 0U) {
                if ((flags & StaticPoiRoomWaypointMask) == 0U
                    || (flags & StaticPoiRoomPresetUnitsAddedMask) == 0U
                    || *reinterpret_cast<void**>(
                        room + RoomPresetUnitOffset) == nullptr) {
                    StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
                    { sehResult = false; return; }
                }
                { sehResult = true; return; }
            }
            if (*reinterpret_cast<void**>(room + RoomActiveRoomOffset) != nullptr
                || (flags & StaticPoiRoomHasRoomMask) != 0U) {
                StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
                { sehResult = false; return; }
            }

            if (*reinterpret_cast<std::uint64_t*>(
                    room + RoomNearCountOffset) == 0U) {
                BuildNearRoomLinks(dataContext, room);
            }
            InitializeStaticRoom(dataContext, room);
            AddStaticRoomTiles(dataContext, room);
            flags = *reinterpret_cast<std::uint32_t*>(room + RoomFlagsOffset);
            if (*reinterpret_cast<void**>(room + RoomActiveRoomOffset) != nullptr
                || (flags & StaticPoiRoomHasRoomMask) == 0U) {
                if (*reinterpret_cast<void**>(room + RoomActiveRoomOffset)
                        == nullptr
                    && (flags & StaticPoiRoomHasRoomMask) != 0U) {
                    ReleaseStaticRoom(room, 0);
                }
                StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
                { sehResult = false; return; }
            }
            lease = {.room = room, .owned = true};
            StaticRoomsMaterialized.fetch_add(1U, std::memory_order_relaxed);
            { sehResult = true; return; }
        })) {
        StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
        lease = {};
        return false;
    }
    return sehResult;
}

auto ReleaseStaticClientRoom(
        StaticClientRoomLease& lease) noexcept -> bool {
    if (!lease.owned || lease.room == nullptr || ReleaseStaticRoom == nullptr) {
        lease = {};
        return false;
    }
    auto* const room = static_cast<std::uint8_t*>(lease.room);
    lease = {};
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            const auto flags = *reinterpret_cast<std::uint32_t*>(
                room + RoomFlagsOffset);
            if (*reinterpret_cast<void**>(room + RoomActiveRoomOffset) != nullptr
                || (flags & StaticPoiRoomHasRoomMask) == 0U) {
                StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
                { sehResult = false; return; }
            }
            ReleaseStaticRoom(room, 0);
            if (*reinterpret_cast<void**>(room + RoomActiveRoomOffset) != nullptr
                || (*reinterpret_cast<std::uint32_t*>(room + RoomFlagsOffset)
                    & StaticPoiRoomHasRoomMask) != 0U) {
                StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
                { sehResult = false; return; }
            }
            StaticRoomsReleased.fetch_add(1U, std::memory_order_relaxed);
            { sehResult = true; return; }
        })) {
        StaticRoomFailures.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    return sehResult;
}

auto RevealCurrentAct() noexcept -> RevealOutcome {
    if (!BridgeActive.load(std::memory_order_acquire)) {
        return RevealOutcome::Unavailable;
    }
    if (SubmitNativeActReveal()) return RevealOutcome::Complete;
    RevealFailures.fetch_add(1U, std::memory_order_relaxed);
    return RevealOutcome::Unavailable;
}

auto ArmRevealAll() noexcept -> RevealOutcome {
    if (!RevealMapReady()) {
        return RevealOutcome::Unavailable;
    }
    if (RevealAllArmed.load(std::memory_order_acquire)) {
        return RevealOutcome::Armed;
    }
    RevealAllArmed.store(true, std::memory_order_release);
    return RevealOutcome::Armed;
}

auto ToggleRevealAll() noexcept -> RevealOutcome {
    if (!RevealMapReady()) {
        return RevealOutcome::Unavailable;
    }
    if (RevealAllArmed.exchange(true, std::memory_order_acq_rel)) {
        RevealAllArmed.store(false, std::memory_order_release);
        return RevealOutcome::Disarmed;
    }
    return RevealOutcome::Armed;
}

auto DisableRevealAll() noexcept -> RevealOutcome {
    RevealAllArmed.store(false, std::memory_order_release);
    return RevealOutcome::Disarmed;
}

auto IsRevealEngineActive() noexcept -> bool {
    return Active.load(std::memory_order_acquire);
}

auto IsRevealAllArmed() noexcept -> bool {
    return RevealAllArmed.load(std::memory_order_acquire);
}

auto GetRevealCounters() noexcept -> RevealCounters {
    return {
        .levels = LevelsRevealed.load(std::memory_order_relaxed),
        .rooms = RoomsRevealed.load(std::memory_order_relaxed),
        .failures = RevealFailures.load(std::memory_order_relaxed),
        .traversalLimits = TraversalLimits.load(std::memory_order_relaxed),
        .staticRoomCandidates = StaticRoomCandidates.load(
            std::memory_order_relaxed),
        .staticRoomsMaterialized = StaticRoomsMaterialized.load(
            std::memory_order_relaxed),
        .staticRoomsReleased = StaticRoomsReleased.load(
            std::memory_order_relaxed),
        .staticRoomFailures = StaticRoomFailures.load(
            std::memory_order_relaxed),
    };
}

} // namespace RuffnecKk::MapSense
