#include "native_automap_marker.hpp"
#include "automap_projection.hpp"
#include "drop_markers_native.hpp"
#include "game_sites.hpp"
#include "esr_startup_diagnostic.hpp"
#include "automap_hook_bridge.hpp"
#include "unit_reads.hpp"

#include "navigation_engine.hpp"
#include "native_automap_missile.hpp"
#include "native_automap_poi.hpp"

#include <D2RLPlugin/api.h>

#include <windows.h>

#include <RuffnecKk/seh_call.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace RuffnecKk::MapSense {
namespace {

const std::uintptr_t& RenderAutomapUnitRva = GameSites::Rva(GameSites::Table::RenderAutomapUnit);

constexpr std::uint32_t MaximumSupportedLevelId = 65'535;
constexpr std::uint32_t MaximumSubtile = (std::numeric_limits<std::uint16_t>::max)();
constexpr std::uint32_t MonsterModeDeath = 0;
constexpr std::uint32_t MonsterModeDead = 12;
constexpr std::uint32_t PhysicalResistanceStatId = 36;
constexpr std::uint32_t MagicResistanceStatId = 37;
constexpr std::uint32_t FireResistanceStatId = 39;
constexpr std::uint32_t LightningResistanceStatId = 41;
constexpr std::uint32_t ColdResistanceStatId = 43;
constexpr std::uint32_t PoisonResistanceStatId = 45;
constexpr std::uint64_t MarkerLifetimeMilliseconds = 250;
// Discovery is deliberately slower than the bounded live refresh. Positions
// are refreshed through unit handles; repeating the full metadata/immunity
// walk at marker cadence would put the expensive work back on the renderer hot
// path.
constexpr std::uint64_t MonsterTableScanIntervalMilliseconds = 100;
constexpr std::size_t DistanceBandCount = 4;
constexpr std::size_t MaximumUnitsPerMonsterTableScan =
    MaximumNativeAutomapMarkers;
constexpr std::uint64_t ObservationsPerChunk = 4'096;
constexpr std::uint64_t InitialObservationChunkCount = 16;
constexpr std::uint32_t ObservationBufferCount = 2;

struct NativePoint final {
    std::int32_t x{};
    std::int32_t y{};
};

struct Candidate final {
    std::uint32_t unitId{};
    std::int32_t classId{-1};
    std::int32_t superUniqueIndex{-1};
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t nativeWidth{};
    std::int32_t nativeHeight{};
    MonsterRank rank{MonsterRank::Normal};
    std::uint8_t immunityMask{};
    std::uint64_t distanceSquared{};
    std::uint64_t observedTick{};
    std::uint64_t epoch{};
};

struct TrackedMonster final {
    D2RL::UnitHandle handle{};
    std::uint32_t unitId{};
    std::int32_t classId{-1};
    std::int32_t superUniqueIndex{-1};
    MonsterRank rank{MonsterRank::Normal};
    std::uint8_t immunityMask{};
};

struct MonsterScanContext final {
    AutomapFrame automapFrame{};
    std::uint16_t playerSubtileX{};
    std::uint16_t playerSubtileY{};
    D2RL::DataTables::Bank bank{};
    std::int32_t nativeWidth{};
    std::int32_t nativeHeight{};
    std::int32_t clipLeft{};
    std::int32_t clipTop{};
    std::int32_t clipWidth{};
    std::int32_t clipHeight{};
    std::uint64_t currentTick{};
    std::uint64_t epoch{};
};

struct AtomicFlagRelease final {
    std::atomic_flag& flag;

    explicit AtomicFlagRelease(std::atomic_flag& value) noexcept
        : flag(value) {}
    AtomicFlagRelease(const AtomicFlagRelease&) = delete;
    auto operator=(const AtomicFlagRelease&) -> AtomicFlagRelease& = delete;

    ~AtomicFlagRelease() {
        flag.clear(std::memory_order_release);
    }
};

struct ObservationChunk final {
    std::array<Candidate, ObservationsPerChunk> observations{};
    std::atomic<ObservationChunk*> next{};
};

struct ObservationBuffer final {
    ObservationChunk* first{};
    std::atomic<std::uint64_t> count{};
    std::atomic<std::uint32_t> writers{};
    std::atomic<std::uint64_t> epoch{};

    ObservationBuffer() = default;
    ObservationBuffer(const ObservationBuffer&) = delete;
    auto operator=(const ObservationBuffer&) -> ObservationBuffer& = delete;

    ~ObservationBuffer() {
        auto* chunk = first;
        while (chunk != nullptr) {
            auto* const next = chunk->next.load(std::memory_order_relaxed);
            delete chunk;
            chunk = next;
        }
    }
};

using RenderAutomapUnitFn = void(__fastcall*)(
    void* unit,
    void* automapContext) noexcept;
RenderAutomapUnitFn OriginalRenderAutomapUnit{};
const D2RL::PluginContext* DiagnosticContext{};
std::atomic<const D2RL::PluginContext*> LogContext{};

std::atomic_bool Active{};
// The services only the monster scan needs were found; the automap pass (objects, POI, navigation
// projection, missiles) runs without them.
std::atomic_bool MonstersAvailable{};
std::atomic_bool CollectionEnabled{};
std::atomic_bool ImmunityCollectionEnabled{};
std::atomic_bool LocalPlayerFrameAlive{};
std::atomic<std::uint64_t> Epoch{};
std::atomic<std::uint64_t> LastAutomapPulseTick{};
std::atomic<std::uint64_t> LastMonsterTableScanTick{};
std::atomic<std::uint64_t> PublishedSequence{};
std::atomic<std::uint64_t> TrackedMarkerCount{};
Detail::NavigationProjectionDiagnosticCache NavigationProjectionDiagnostics;
std::atomic_flag NavigationProjectionDiagnosticsLock = ATOMIC_FLAG_INIT;
std::array<ObservationBuffer, ObservationBufferCount> ObservationBuffers{};
std::atomic<std::uint64_t> ActiveObservationState{};
std::int32_t PendingObservationBuffer{-1};
std::uint64_t RendererEpoch{};
std::uint64_t LastPurgeTick{};
std::unordered_map<std::uint32_t, Candidate> MarkerCache;
std::atomic_flag NativeAutomapViewportLock = ATOMIC_FLAG_INIT;
NativeAutomapViewportSnapshot PublishedNativeAutomapViewport{};
std::vector<TrackedMonster> TrackedMonsters;
std::vector<TrackedMonster> DiscoveryScratch;
std::vector<D2RL::Units::UnitInfo> DiscoveryUnits;
std::uint64_t TrackedMonsterEpoch{};
std::atomic_flag TrackedMonsterLock = ATOMIC_FLAG_INIT;
std::atomic<std::uint64_t> TrackedMonsterCount{};
std::int64_t PerformanceCounterFrequency{};

std::atomic<std::uint64_t> AutomapPulses{};
std::atomic<std::uint64_t> MonsterTableScans{};
std::atomic<std::uint64_t> MonsterPositionRefreshes{};
std::atomic<std::uint64_t> TrackedIdsResolved{};
std::atomic<std::uint64_t> TrackedIdsMissing{};
std::atomic<std::uint64_t> MonsterTraversalLimits{};
std::atomic<std::uint64_t> UnitsObserved{};
std::atomic<std::uint64_t> MonstersObserved{};
std::atomic<std::uint64_t> ModeRejected{};
std::atomic<std::uint64_t> UnitFlagRejected{};
std::atomic<std::uint64_t> ClassRejected{};
std::atomic<std::uint64_t> AlignmentRejected{};
std::atomic<std::uint64_t> MetadataFaults{};
std::atomic<std::uint64_t> HostilesObserved{};
std::atomic<std::uint64_t> HostilesThrough80{};
std::atomic<std::uint64_t> HostilesFrom81Through140{};
std::atomic<std::uint64_t> HostilesFrom141Through220{};
std::atomic<std::uint64_t> HostilesBeyond220{};
std::atomic<std::uint64_t> ProjectionRejected{};
std::atomic<std::uint64_t> NativeClipRejected{};
std::array<std::atomic<std::uint64_t>, DistanceBandCount>
    AcceptedByDistanceBand{};
std::array<std::atomic<std::uint64_t>, DistanceBandCount>
    ClipRejectedByDistanceBand{};
std::atomic<std::uint64_t> CandidatesAccepted{};
std::atomic<std::uint64_t> MarkersInserted{};
std::atomic<std::uint64_t> MarkersRefreshed{};
std::atomic<std::uint64_t> MarkersExpired{};
std::atomic<std::uint64_t> ContentionWaits{};
std::atomic<std::uint64_t> StorageFailures{};
std::atomic<std::uint64_t> AccessFaults{};
std::atomic<std::uint64_t> MaximumDiscoveryMicroseconds{};
std::atomic<std::uint64_t> TotalDiscoveryMicroseconds{};
std::atomic<std::uint64_t> DiscoveryTimingSamples{};
std::atomic<std::uint64_t> MaximumRefreshMicroseconds{};
std::atomic<std::uint64_t> TotalRefreshMicroseconds{};
std::atomic<std::uint64_t> RefreshTimingSamples{};
std::atomic<std::uint64_t> MaximumHostileDistanceSquared{};
std::atomic<std::uint64_t> MaximumAcceptedDistanceSquared{};
std::atomic<std::uint64_t> MaximumPublishedDistanceSquared{};
std::atomic<NativeAutomapLevelObservedCallback> LevelObservedCallback{};
std::atomic<void*> LevelObservedUserData{};
std::atomic<std::uint64_t> NativeNavigationLocalPlayerPasses{};
std::atomic<std::uint64_t> NativeNavigationDeadPlayerPasses{};
std::atomic<std::uint64_t> NativeNavigationObservationAttempts{};
std::atomic<std::uint64_t> NativeNavigationLevelReadFailures{};
std::atomic<std::uint64_t> NativeNavigationViewportFailures{};
std::atomic<std::uint64_t> NativeNavigationCoordinatedPasses{};
std::atomic<std::uint64_t> NativeNavigationFaults{};

static_assert(std::is_trivially_copyable_v<NativeAutomapMarkerSnapshot>);
static_assert(std::is_standard_layout_v<NativeAutomapMarkerSnapshot>);
static_assert(sizeof(Candidate) == 56U);
static_assert(sizeof(NativeAutomapMarkerSnapshot) == 48U);
static_assert(
    static_cast<std::size_t>(
        Detail::WorldSubtileDistanceBand::Beyond220) + 1U
    == DistanceBandCount);
static_assert(
    Detail::MaximumNavigationProjectionDiagnosticEntries
    >= MaximumNavigationDestinations);

void UpdateMaximum(
        std::atomic<std::uint64_t>& destination,
        std::uint64_t candidate) noexcept {
    auto current = destination.load(std::memory_order_relaxed);
    while (current < candidate
        && !destination.compare_exchange_weak(
            current,
            candidate,
            std::memory_order_relaxed,
            std::memory_order_relaxed)) {
    }
}

auto DistanceFromSquared(std::uint64_t squared) noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(std::llround(
        std::sqrt(static_cast<long double>(squared))));
}

[[nodiscard]] auto PerformanceCounterMicroseconds() noexcept
        -> std::uint64_t {
    LARGE_INTEGER counter{};
    if (QueryPerformanceCounter(&counter) == FALSE
        || counter.QuadPart < 0 || PerformanceCounterFrequency <= 0) {
        return 0U;
    }
    const auto wholeSeconds = counter.QuadPart / PerformanceCounterFrequency;
    const auto remainder = counter.QuadPart % PerformanceCounterFrequency;
    return static_cast<std::uint64_t>(wholeSeconds) * UINT64_C(1000000)
        + static_cast<std::uint64_t>(
            (remainder * INT64_C(1000000))
                / PerformanceCounterFrequency);
}

auto IsRecent(
        std::uint64_t tick,
        std::uint64_t currentTick) noexcept -> bool {
    return tick != 0 && currentTick >= tick
        && (currentTick - tick) <= MarkerLifetimeMilliseconds;
}

auto ProjectNavigationClient(
        void* borrowedAutomapContext,
        std::int32_t clientX,
        std::int32_t clientY,
        NavigationNativePoint& output) noexcept -> bool {
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            sehResult = borrowedAutomapContext != nullptr
                && ProjectClientToAutomap(
                    *static_cast<const AutomapFrame*>(borrowedAutomapContext),
                    clientX, clientY, output.x, output.y);
        })) {
        return false;
    }
    return sehResult;
}

void MixNavigationDiagnosticValue(
        std::uint64_t& hash,
        std::uint64_t value) noexcept {
    for (std::uint32_t shift = 0U; shift < 64U; shift += 8U) {
        hash ^= static_cast<std::uint8_t>(value >> shift);
        hash *= UINT64_C(1099511628211);
    }
}

[[nodiscard]] auto ShouldLogNavigationProjectionDiagnostic(
        const NavigationProjectionDiagnostic& diagnostic,
        std::uint64_t fingerprint) noexcept -> bool {
    while (NavigationProjectionDiagnosticsLock.test_and_set(
            std::memory_order_acquire)) {
        YieldProcessor();
    }
    const auto shouldLog = NavigationProjectionDiagnostics.ShouldLog(
        diagnostic.currentLevelId,
        static_cast<std::uint8_t>(diagnostic.destination.kind),
        diagnostic.destination.destinationId,
        fingerprint);
    NavigationProjectionDiagnosticsLock.clear(std::memory_order_release);
    return shouldLog;
}

[[nodiscard]] auto NavigationKindName(
        NavigationLineKind kind) noexcept -> const char* {
    switch (kind) {
        case NavigationLineKind::Waypoint: return "waypoint";
        case NavigationLineKind::Progression: return "progression";
        case NavigationLineKind::CustomLevel: return "custom";
        case NavigationLineKind::Quest: return "quest";
    }
    return "unknown";
}

void LogNavigationProjectionDiagnostic(
        const NavigationProjectionDiagnostic& diagnostic,
        void* userData) noexcept {
    const auto* const context = static_cast<const D2RL::PluginContext*>(
        userData);
    if (context == nullptr || context != DiagnosticContext) return;

    auto fingerprint = UINT64_C(1469598103934665603);
    MixNavigationDiagnosticValue(
        fingerprint,
        static_cast<std::uint32_t>(diagnostic.currentLevelId));
    MixNavigationDiagnosticValue(
        fingerprint,
        static_cast<std::uint8_t>(diagnostic.destination.kind));
    MixNavigationDiagnosticValue(
        fingerprint,
        diagnostic.destination.destinationId);
    MixNavigationDiagnosticValue(
        fingerprint,
        static_cast<std::uint32_t>(diagnostic.destination.subtileX));
    MixNavigationDiagnosticValue(
        fingerprint,
        static_cast<std::uint32_t>(diagnostic.destination.subtileY));
    MixNavigationDiagnosticValue(
        fingerprint,
        diagnostic.playerProjected ? 1U : 0U);
    MixNavigationDiagnosticValue(
        fingerprint,
        diagnostic.destinationProjected ? 1U : 0U);
    MixNavigationDiagnosticValue(
        fingerprint,
        diagnostic.lineClipped ? 1U : 0U);
    MixNavigationDiagnosticValue(
        fingerprint,
        static_cast<std::uint32_t>(diagnostic.clipLeft));
    MixNavigationDiagnosticValue(
        fingerprint,
        static_cast<std::uint32_t>(diagnostic.clipTop));
    MixNavigationDiagnosticValue(
        fingerprint,
        static_cast<std::uint32_t>(diagnostic.clipWidth));
    MixNavigationDiagnosticValue(
        fingerprint,
        static_cast<std::uint32_t>(diagnostic.clipHeight));

    if (!ShouldLogNavigationProjectionDiagnostic(diagnostic, fingerprint)) {
        return;
    }

    char message[768]{};
    std::snprintf(
        message,
        sizeof(message),
        "MapSense diagnostic projection: level=%d kind=%s id=%llu; player-client=(%d,%d) projected=%d:(%d,%d); destination-subtile=(%d,%d) client=%d:(%d,%d) projected=%d:(%d,%d); clip=(%d,%d,%d,%d) accepted=%d line=(%d,%d)->(%d,%d).",
        diagnostic.currentLevelId,
        NavigationKindName(diagnostic.destination.kind),
        static_cast<unsigned long long>(
            diagnostic.destination.destinationId),
        diagnostic.playerClientX,
        diagnostic.playerClientY,
        diagnostic.playerProjected ? 1 : 0,
        diagnostic.projectedPlayer.x,
        diagnostic.projectedPlayer.y,
        diagnostic.destination.subtileX,
        diagnostic.destination.subtileY,
        diagnostic.destinationConverted ? 1 : 0,
        diagnostic.destinationClient.x,
        diagnostic.destinationClient.y,
        diagnostic.destinationProjected ? 1 : 0,
        diagnostic.projectedDestination.x,
        diagnostic.projectedDestination.y,
        diagnostic.clipLeft,
        diagnostic.clipTop,
        diagnostic.clipWidth,
        diagnostic.clipHeight,
        diagnostic.lineClipped ? 1 : 0,
        diagnostic.clippedStart.x,
        diagnostic.clippedStart.y,
        diagnostic.clippedEnd.x,
        diagnostic.clippedEnd.y);
    context->LogInfo(message);
}

void ObserveNavigationPlayerPass(const D2RL::Units::UnitInfo& player) noexcept {
    NativeNavigationObservationAttempts.fetch_add(1U, std::memory_order_relaxed);
    if (!RuffnecKk::SehCall([&] {
            if (player.levelId == 0U || player.levelId > MaximumSupportedLevelId) {
                NativeNavigationLevelReadFailures.fetch_add(
                    1U, std::memory_order_relaxed);
                return;
            }
            const auto currentLevelId = static_cast<std::int32_t>(player.levelId);
            const bool inTown = (player.flags & D2RL::Units::UnitInTown) != 0U;

            // A failed read leaves an empty clip, and a size of 0 when the view is unknown.
            AutomapFrame frame{};
            (void)ReadAutomapFrame(frame);
            const auto nativeWidth = frame.nativeWidth;
            const auto nativeHeight = frame.nativeHeight;
            if (nativeWidth <= 0 || nativeHeight <= 0
                || nativeWidth > 32768 || nativeHeight > 32768) {
                NativeNavigationViewportFailures.fetch_add(
                    1U, std::memory_order_relaxed);
            }
            // Player-origin observation is independent of valid render dimensions.
            // The engine and downstream viewport/POI consumers reject dimensions
            // where their own projection work requires them.
            const auto* const diagnosticContext = DiagnosticContext;
            const auto playerClient = Detail::ClientFromPreciseSubtile(
                player.preciseX, player.preciseY);
            const NavigationAutomapPass pass{
                .currentLevelId = currentLevelId,
                .inTown = inTown,
                .playerClientX = playerClient.x,
                .playerClientY = playerClient.y,
                .hasPlayerSubtile = player.x <= MaximumSubtile && player.y <= MaximumSubtile,
                .playerSubtile = {
                    .x = static_cast<std::int32_t>(player.x),
                    .y = static_cast<std::int32_t>(player.y),
                },
                .nativeWidth = nativeWidth,
                .nativeHeight = nativeHeight,
                .clipLeft = frame.clipLeft,
                .clipTop = frame.clipTop,
                .clipWidth = frame.clipWidth,
                .clipHeight = frame.clipHeight,
                .projectClient = ProjectNavigationClient,
                .borrowedAutomapContext = &frame,
                .diagnostic = diagnosticContext != nullptr
                    ? LogNavigationProjectionDiagnostic
                    : nullptr,
                .diagnosticUserData = const_cast<D2RL::PluginContext*>(
                    diagnosticContext),
            };
            NativeAutomapViewportSnapshot viewport{
                .nativeWidth = pass.nativeWidth,
                .nativeHeight = pass.nativeHeight,
                .clipLeft = pass.clipLeft,
                .clipTop = pass.clipTop,
                .clipWidth = pass.clipWidth,
                .clipHeight = pass.clipHeight,
                .observedTick = static_cast<std::uint64_t>(GetTickCount64()),
                .epoch = Epoch.load(std::memory_order_acquire),
            };
            NativeAutomapClipBounds clipBounds{};
            if (TryResolveNativeAutomapClipBounds(viewport, clipBounds)
                && !NativeAutomapViewportLock.test_and_set(
                    std::memory_order_acquire)) {
                PublishedNativeAutomapViewport = viewport;
                NativeAutomapViewportLock.clear(std::memory_order_release);
            }
            RunNativeAutomapObservation(pass, [&]() noexcept {
                const auto observation = ObserveNavigationAutomapPass(pass);
                ObserveNativeAutomapPoiPass(NativeAutomapPoiPass{
                    .currentLevelId = currentLevelId,
                    .inTown = inTown,
                    .playerClientX = pass.playerClientX,
                    .playerClientY = pass.playerClientY,
                    .nativeWidth = nativeWidth,
                    .nativeHeight = nativeHeight,
                    .clipLeft = pass.clipLeft,
                    .clipTop = pass.clipTop,
                    .clipWidth = pass.clipWidth,
                    .clipHeight = pass.clipHeight,
                    .projectClient = pass.projectClient,
                    .borrowedAutomapContext = &frame,
                });
                return observation;
            }, LevelObservedCallback.load(std::memory_order_acquire),
                LevelObservedUserData.load(std::memory_order_acquire));
            NativeNavigationCoordinatedPasses.fetch_add(
                1U, std::memory_order_relaxed);
        })) {
        // Navigation is an optional observer. A bad transient native object
        // suppresses this pulse without affecting D2R or monster markers.
        NativeNavigationFaults.fetch_add(1U, std::memory_order_relaxed);
    }
}

void ResetPublishedMarkers(bool resetCounters) noexcept {
    LocalPlayerFrameAlive.store(false, std::memory_order_release);
    Epoch.fetch_add(1U, std::memory_order_acq_rel);
    LastAutomapPulseTick.store(0U, std::memory_order_release);
    LastMonsterTableScanTick.store(0U, std::memory_order_release);
    TrackedMarkerCount.store(0U, std::memory_order_release);
    TrackedMonsterCount.store(0U, std::memory_order_release);
    PublishedSequence.fetch_add(1U, std::memory_order_acq_rel);
    if (!resetCounters) return;
    AutomapPulses.store(0U, std::memory_order_relaxed);
    MonsterTableScans.store(0U, std::memory_order_relaxed);
    MonsterPositionRefreshes.store(0U, std::memory_order_relaxed);
    TrackedIdsResolved.store(0U, std::memory_order_relaxed);
    TrackedIdsMissing.store(0U, std::memory_order_relaxed);
    MonsterTraversalLimits.store(0U, std::memory_order_relaxed);
    UnitsObserved.store(0U, std::memory_order_relaxed);
    MonstersObserved.store(0U, std::memory_order_relaxed);
    ModeRejected.store(0U, std::memory_order_relaxed);
    UnitFlagRejected.store(0U, std::memory_order_relaxed);
    ClassRejected.store(0U, std::memory_order_relaxed);
    AlignmentRejected.store(0U, std::memory_order_relaxed);
    MetadataFaults.store(0U, std::memory_order_relaxed);
    HostilesObserved.store(0U, std::memory_order_relaxed);
    HostilesThrough80.store(0U, std::memory_order_relaxed);
    HostilesFrom81Through140.store(0U, std::memory_order_relaxed);
    HostilesFrom141Through220.store(0U, std::memory_order_relaxed);
    HostilesBeyond220.store(0U, std::memory_order_relaxed);
    ProjectionRejected.store(0U, std::memory_order_relaxed);
    NativeClipRejected.store(0U, std::memory_order_relaxed);
    for (auto& counter : AcceptedByDistanceBand) {
        counter.store(0U, std::memory_order_relaxed);
    }
    for (auto& counter : ClipRejectedByDistanceBand) {
        counter.store(0U, std::memory_order_relaxed);
    }
    CandidatesAccepted.store(0U, std::memory_order_relaxed);
    MarkersInserted.store(0U, std::memory_order_relaxed);
    MarkersRefreshed.store(0U, std::memory_order_relaxed);
    MarkersExpired.store(0U, std::memory_order_relaxed);
    ContentionWaits.store(0U, std::memory_order_relaxed);
    StorageFailures.store(0U, std::memory_order_relaxed);
    AccessFaults.store(0U, std::memory_order_relaxed);
    MaximumDiscoveryMicroseconds.store(0U, std::memory_order_relaxed);
    TotalDiscoveryMicroseconds.store(0U, std::memory_order_relaxed);
    DiscoveryTimingSamples.store(0U, std::memory_order_relaxed);
    MaximumRefreshMicroseconds.store(0U, std::memory_order_relaxed);
    TotalRefreshMicroseconds.store(0U, std::memory_order_relaxed);
    RefreshTimingSamples.store(0U, std::memory_order_relaxed);
    MaximumHostileDistanceSquared.store(0U, std::memory_order_relaxed);
    MaximumAcceptedDistanceSquared.store(0U, std::memory_order_relaxed);
    MaximumPublishedDistanceSquared.store(0U, std::memory_order_relaxed);
}

void BeginAutomapPulse(std::uint64_t currentTick) noexcept {
    AutomapPulses.fetch_add(1U, std::memory_order_relaxed);
    LastAutomapPulseTick.store(currentTick, std::memory_order_release);
}

auto EnsureObservationChunk(
        ObservationBuffer& buffer,
        std::uint64_t chunkIndex) noexcept -> ObservationChunk* {
    auto* chunk = buffer.first;
    if (chunk == nullptr) return nullptr;

    for (std::uint64_t index = 0U; index < chunkIndex; ++index) {
        auto* next = chunk->next.load(std::memory_order_acquire);
        if (next == nullptr) {
            auto* const allocated = new (std::nothrow) ObservationChunk{};
            if (allocated == nullptr) return nullptr;

            auto* expected = static_cast<ObservationChunk*>(nullptr);
            if (!chunk->next.compare_exchange_strong(
                    expected,
                    allocated,
                    std::memory_order_acq_rel,
                    std::memory_order_acquire)) {
                delete allocated;
                next = expected;
            } else {
                next = allocated;
            }
        }
        chunk = next;
    }
    return chunk;
}

constexpr auto ObservationBufferIndex(std::uint64_t state) noexcept
        -> std::uint32_t {
    return static_cast<std::uint32_t>(state & 1U);
}

constexpr auto NextObservationState(std::uint64_t state) noexcept
        -> std::uint64_t {
    const auto generation = (state >> 1U) + 1U;
    const auto nextIndex = ObservationBufferIndex(state) ^ 1U;
    return (generation << 1U) | nextIndex;
}

[[nodiscard]] auto BuildMonsterScanContext(
        const D2RL::Units::UnitInfo& player,
        std::uint64_t currentTick,
        std::uint64_t epoch,
        MonsterScanContext& output) noexcept -> bool {
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            if (player.x > MaximumSubtile || player.y > MaximumSubtile) return;

            AutomapFrame frame{};
            if (!ReadAutomapFrame(frame)
                || frame.nativeWidth > 32768 || frame.nativeHeight > 32768
                || frame.clipWidth <= 0 || frame.clipHeight <= 0) {
                return;
            }

            output = {
                .automapFrame = frame,
                .playerSubtileX = static_cast<std::uint16_t>(player.x),
                .playerSubtileY = static_cast<std::uint16_t>(player.y),
                .bank = player.bank,
                .nativeWidth = frame.nativeWidth,
                .nativeHeight = frame.nativeHeight,
                .clipLeft = frame.clipLeft,
                .clipTop = frame.clipTop,
                .clipWidth = frame.clipWidth,
                .clipHeight = frame.clipHeight,
                .currentTick = currentTick,
                .epoch = epoch,
            };
            sehResult = true;
        })) {
        AccessFaults.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    return sehResult;
}

void RecordRefreshDistanceBand(
        std::array<std::atomic<std::uint64_t>, DistanceBandCount>& counters,
        std::uint64_t distanceSquared) noexcept {
    const auto band = Detail::ClassifyWorldSubtileDistanceSquared(
        distanceSquared);
    counters[static_cast<std::size_t>(band)].fetch_add(
        1U,
        std::memory_order_relaxed);
}

void RecordHostileDistanceBand(std::uint64_t distanceSquared) noexcept {
    switch (Detail::ClassifyWorldSubtileDistanceSquared(distanceSquared)) {
        case Detail::WorldSubtileDistanceBand::Through80:
            HostilesThrough80.fetch_add(1U, std::memory_order_relaxed);
            return;
        case Detail::WorldSubtileDistanceBand::From81Through140:
            HostilesFrom81Through140.fetch_add(1U, std::memory_order_relaxed);
            return;
        case Detail::WorldSubtileDistanceBand::From141Through220:
            HostilesFrom141Through220.fetch_add(1U, std::memory_order_relaxed);
            return;
        case Detail::WorldSubtileDistanceBand::Beyond220:
            HostilesBeyond220.fetch_add(1U, std::memory_order_relaxed);
            return;
    }
}

auto DiscoverTrackedMonster(
        const D2RL::Units::UnitInfo& unit,
        const MonsterScanContext& scan,
        TrackedMonster& tracked) noexcept -> bool {
    MonstersObserved.fetch_add(1U, std::memory_order_relaxed);
    if (unit.mode == MonsterModeDeath || unit.mode == MonsterModeDead) {
        ModeRejected.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    // The monster kind also covers units that exist only on the client, such as ambient critters.
    // D2R's native automap rejects those before consulting MonStats, and mercenaries (below).
    if ((unit.flags & D2RL::Units::UnitLocalOnly) != 0U) {
        UnitFlagRejected.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }

    MonsterClassFlags classFlags{};
    if (unit.bank != scan.bank
        || !UnitReads::MonsterClass(scan.bank, unit.identity.classId, classFlags)) {
        MetadataFaults.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    if (!Detail::IsEnemyMarkerClassEligible(classFlags)) {
        ClassRejected.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }

    tracked.handle = UnitReads::Handle(unit.identity);
    D2RL::Units::MonsterInfo monster{};
    if (!UnitReads::Monster(tracked.handle, monster)) {
        MetadataFaults.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    if (monster.hirelingAct != 0U) {
        UnitFlagRejected.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }

    std::int32_t alignment{};
    if (!UnitReads::Alignment(tracked.handle, alignment)) {
        MetadataFaults.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    if (!Detail::IsEnemyMarkerAlignmentEligible(alignment)) {
        AlignmentRejected.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    HostilesObserved.fetch_add(1U, std::memory_order_relaxed);

    tracked.unitId = unit.identity.id;
    tracked.classId = static_cast<std::int32_t>(unit.identity.classId);
    tracked.rank = Detail::ClassifyMonsterRankFlags(monster.typeFlags);
    tracked.superUniqueIndex = tracked.rank == MonsterRank::SuperUnique
            && monster.superUniqueId != D2RL::Units::InvalidUnitId
        ? static_cast<std::int32_t>(monster.superUniqueId)
        : -1;

    if (unit.x > MaximumSubtile || unit.y > MaximumSubtile) {
        MetadataFaults.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    const auto distanceSquared = Detail::SquaredWorldSubtileDistance(
        static_cast<std::uint16_t>(unit.x),
        static_cast<std::uint16_t>(unit.y),
        scan.playerSubtileX,
        scan.playerSubtileY);
    UpdateMaximum(MaximumHostileDistanceSquared, distanceSquared);
    RecordHostileDistanceBand(distanceSquared);

    if (ImmunityCollectionEnabled.load(std::memory_order_acquire)) {
        constexpr std::array<std::uint32_t, 6> stats{
            PhysicalResistanceStatId, FireResistanceStatId, ColdResistanceStatId,
            LightningResistanceStatId, PoisonResistanceStatId, MagicResistanceStatId};
        std::array<std::int32_t, 6> resistances{};
        for (std::size_t index = 0U; index < stats.size(); ++index) {
            if (!UnitReads::Stat(tracked.handle, stats[index], resistances[index])) {
                resistances[index] = 0;
                MetadataFaults.fetch_add(1U, std::memory_order_relaxed);
            }
        }
        tracked.immunityMask = Detail::BuildMonsterImmunityMask(resistances);
    }
    return true;
}

auto RefreshTrackedMonster(
        const TrackedMonster& tracked,
        const MonsterScanContext& scan,
        Candidate& candidate) noexcept -> bool {
    bool sehResult{};
    if (!RuffnecKk::SehCall([&] {
            D2RL::Units::UnitInfo unit{};
            if (!UnitReads::Info(tracked.handle, unit)) {
                TrackedIdsMissing.fetch_add(1U, std::memory_order_relaxed);
                { sehResult = false; return; }
            }
            TrackedIdsResolved.fetch_add(1U, std::memory_order_relaxed);

            if (unit.mode == MonsterModeDeath || unit.mode == MonsterModeDead
                || unit.x > MaximumSubtile || unit.y > MaximumSubtile) {
                { sehResult = false; return; }
            }

            const auto distanceSquared = Detail::SquaredWorldSubtileDistance(
                static_cast<std::uint16_t>(unit.x),
                static_cast<std::uint16_t>(unit.y),
                scan.playerSubtileX,
                scan.playerSubtileY);
            const auto client = Detail::ClientFromPreciseSubtile(unit.preciseX, unit.preciseY);
            NativePoint projected{};
            if (!ProjectClientToAutomap(scan.automapFrame, client.x, client.y,
                    projected.x, projected.y)) {
                ProjectionRejected.fetch_add(1U, std::memory_order_relaxed);
                { sehResult = false; return; }
            }

            if (projected.x < scan.clipLeft || projected.y < scan.clipTop
                || static_cast<std::int64_t>(projected.x)
                    >= static_cast<std::int64_t>(scan.clipLeft) + scan.clipWidth
                || static_cast<std::int64_t>(projected.y)
                    >= static_cast<std::int64_t>(scan.clipTop) + scan.clipHeight) {
                NativeClipRejected.fetch_add(1U, std::memory_order_relaxed);
                RecordRefreshDistanceBand(
                    ClipRejectedByDistanceBand,
                    distanceSquared);
                { sehResult = false; return; }
            }

            RecordRefreshDistanceBand(AcceptedByDistanceBand, distanceSquared);

            candidate = {
                .unitId = tracked.unitId,
                .classId = tracked.classId,
                .superUniqueIndex = tracked.superUniqueIndex,
                .x = projected.x,
                .y = projected.y,
                .nativeWidth = scan.nativeWidth,
                .nativeHeight = scan.nativeHeight,
                .rank = tracked.rank,
                .immunityMask = tracked.immunityMask,
                .distanceSquared = distanceSquared,
                .observedTick = scan.currentTick,
                .epoch = scan.epoch,
            };
            UpdateMaximum(MaximumAcceptedDistanceSquared, distanceSquared);
            { sehResult = true; return; }
        })) {
        AccessFaults.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    return sehResult;
}

auto BeginObservationFrame(
        std::uint64_t epoch,
        ObservationBuffer*& output) noexcept -> bool {
    output = nullptr;
    for (std::uint32_t attempt = 0U; attempt < 2U; ++attempt) {
        const auto observationState = ActiveObservationState.load(
            std::memory_order_acquire);
        const auto bufferIndex = ObservationBufferIndex(observationState);
        auto& buffer = ObservationBuffers[bufferIndex];
        buffer.writers.fetch_add(1U, std::memory_order_acq_rel);
        if (observationState != ActiveObservationState.load(
                std::memory_order_acquire)) {
            buffer.writers.fetch_sub(1U, std::memory_order_release);
            ContentionWaits.fetch_add(1U, std::memory_order_relaxed);
            continue;
        }
        if (epoch != Epoch.load(std::memory_order_acquire)) {
            buffer.writers.fetch_sub(1U, std::memory_order_acq_rel);
            return false;
        }
        if (buffer.epoch.load(std::memory_order_acquire) != epoch) {
            // The producer owns this active buffer until writers reaches zero.
            // Initialize a fresh epoch immediately instead of dropping the
            // first marker frame while waiting for Present to rotate buffers.
            buffer.count.store(0U, std::memory_order_relaxed);
            buffer.epoch.store(epoch, std::memory_order_release);
        }
        output = &buffer;
        return true;
    }
    ContentionWaits.fetch_add(1U, std::memory_order_relaxed);
    return false;
}

[[nodiscard]] auto ClaimMonsterTableScan(
        std::uint64_t currentTick) noexcept -> bool {
    auto previous = LastMonsterTableScanTick.load(std::memory_order_acquire);
    for (;;) {
        if (previous != 0U && currentTick >= previous
            && (currentTick - previous)
                < MonsterTableScanIntervalMilliseconds) {
            return false;
        }
        if (LastMonsterTableScanTick.compare_exchange_weak(
                previous,
                currentTick,
                std::memory_order_acq_rel,
                std::memory_order_acquire)) {
            return true;
        }
    }
}

void DiscoverClientMonsterTable(const MonsterScanContext& scan) noexcept {
    const auto started = PerformanceCounterMicroseconds();
    MonsterTableScans.fetch_add(1U, std::memory_order_relaxed);
    DiscoveryUnits.clear();
    DiscoveryScratch.clear();
    // Copy the units first: the walk ends before any other service call runs.
    bool complete = true;
    const auto collect = [](const D2RL::PluginContext*, const D2RL::Units::UnitInfo* unit,
                             void* data) noexcept -> D2RL::Units::Visit {
        if (DiscoveryUnits.size() >= MaximumUnitsPerMonsterTableScan) {
            *static_cast<bool*>(data) = false;
            return D2RL::Units::Visit::Stop;
        }
        UnitsObserved.fetch_add(1U, std::memory_order_relaxed);
        DiscoveryUnits.push_back(*unit); // reserved at load
        return D2RL::Units::Visit::Continue;
    };
    if (!UnitReads::ForEach(D2RL::Units::KindMonster, collect, &complete)) {
        AccessFaults.fetch_add(1U, std::memory_order_relaxed);
    } else if (!complete) {
        MonsterTraversalLimits.fetch_add(1U, std::memory_order_relaxed);
    } else {
        for (const auto& unit : DiscoveryUnits) {
            TrackedMonster tracked{};
            if (DiscoverTrackedMonster(unit, scan, tracked)) DiscoveryScratch.push_back(tracked);
        }
        if (Epoch.load(std::memory_order_acquire) == scan.epoch) {
            TrackedMonsters.swap(DiscoveryScratch);
            TrackedMonsterCount.store(
                static_cast<std::uint64_t>(TrackedMonsters.size()),
                std::memory_order_release);
        }
    }
    const auto finished = PerformanceCounterMicroseconds();
    if (started != 0U && finished >= started) {
        const auto elapsed = finished - started;
        UpdateMaximum(MaximumDiscoveryMicroseconds, elapsed);
        TotalDiscoveryMicroseconds.fetch_add(
            elapsed,
            std::memory_order_relaxed);
        DiscoveryTimingSamples.fetch_add(1U, std::memory_order_relaxed);
    }
}

void RefreshTrackedMonsters(const MonsterScanContext& scan) noexcept {
    const auto started = PerformanceCounterMicroseconds();
    MonsterPositionRefreshes.fetch_add(1U, std::memory_order_relaxed);

    ObservationBuffer* buffer{};
    if (!BeginObservationFrame(scan.epoch, buffer)
        || buffer == nullptr) {
        return;
    }

    auto* chunk = buffer->first;
    std::uint64_t published{};
    for (const auto& tracked : TrackedMonsters) {
        Candidate candidate{};
        if (!RefreshTrackedMonster(tracked, scan, candidate)) continue;

        if (published != 0U
            && published % ObservationsPerChunk == 0U) {
            chunk = chunk != nullptr
                ? chunk->next.load(std::memory_order_acquire)
                : nullptr;
        }
        if (chunk == nullptr) {
            StorageFailures.fetch_add(1U, std::memory_order_relaxed);
            break;
        }
        chunk->observations[published % ObservationsPerChunk] = candidate;
        ++published;
        CandidatesAccepted.fetch_add(1U, std::memory_order_relaxed);
    }
    if (scan.epoch == Epoch.load(std::memory_order_acquire)) {
        // Replace the producer buffer with one complete latest-position frame.
        // Repeated native pulses overwrite it instead of appending duplicate
        // unit IDs while Present is late.
        buffer->count.store(published, std::memory_order_release);
        PublishedSequence.fetch_add(1U, std::memory_order_acq_rel);
    } else {
        buffer->count.store(0U, std::memory_order_release);
    }
    buffer->writers.fetch_sub(1U, std::memory_order_acq_rel);

    const auto finished = PerformanceCounterMicroseconds();
    if (started != 0U && finished >= started) {
        const auto elapsed = finished - started;
        UpdateMaximum(MaximumRefreshMicroseconds, elapsed);
        TotalRefreshMicroseconds.fetch_add(elapsed, std::memory_order_relaxed);
        RefreshTimingSamples.fetch_add(1U, std::memory_order_relaxed);
    }
}

void __fastcall ObserveAutomapUnitAfterNative(void* unit, void*) noexcept {
    if (!Active.load(std::memory_order_acquire)) {
        return;
    }
    ObserveNativeAutomapRenderedUnit(unit);

    // Navigation and the complete client-unit scan share this one canonical
    // automap hook. Both begin only on the local-player pass and retain no
    // native pointer or context after the pass returns.
    const auto local = UnitReads::IsLocalPlayer(unit);
    if (local.has_value() && !*local) return;
    if (local.has_value()) {
        NativeNavigationLocalPlayerPasses.fetch_add(
            1U, std::memory_order_relaxed);
    }
    // No answer about one drawn unit says nothing about the player: it is counted below, and the
    // state of the last player pass stays.
    D2RL::Units::UnitInfo player{};
    if (!local.has_value() || !UnitReads::LocalPlayer(player)) {
        // Not a death: MetadataFaults and one log line tell it apart in diagnostics.
        MetadataFaults.fetch_add(1U, std::memory_order_relaxed);
        static std::atomic_bool logged{};
        if (const auto* const context = LogContext.load(std::memory_order_acquire);
                context != nullptr && !logged.exchange(true, std::memory_order_acq_rel)) {
            context->LogWarn(
                "MapSense: UnitService could not read the local player during an automap pass; markers wait for a pass that can.");
        }
        if (local.has_value()) LocalPlayerFrameAlive.store(false, std::memory_order_release);
        return;
    }
    if (!Detail::IsLocalPlayerAliveMode(player.mode)) {
        NativeNavigationDeadPlayerPasses.fetch_add(
            1U, std::memory_order_relaxed);
        LocalPlayerFrameAlive.store(false, std::memory_order_release);
        return;
    }
    ObserveNavigationPlayerPass(player);
    LocalPlayerFrameAlive.store(true, std::memory_order_release);
    if (!CollectionEnabled.load(std::memory_order_acquire)) return;
    const bool monsters = MonstersAvailable.load(std::memory_order_acquire);
    if (!monsters && !IsNativeAutomapMissileCollectorActive()
        && !HasDropMarkersOnGround()) return;

    const auto currentTick = static_cast<std::uint64_t>(GetTickCount64());
    BeginAutomapPulse(currentTick);
    const auto epoch = Epoch.load(std::memory_order_acquire);
    MonsterScanContext scan{};
    if (!BuildMonsterScanContext(
            player,
            currentTick,
            epoch,
            scan)) {
        return;
    }

    if (HasDropMarkersOnGround()) ProjectDropMarkers(scan.automapFrame);
    ObserveNativeAutomapMissilePlayerPass({
        .automapFrame = &scan.automapFrame,
        .playerSubtileX = scan.playerSubtileX,
        .playerSubtileY = scan.playerSubtileY,
        .nativeWidth = scan.nativeWidth,
        .nativeHeight = scan.nativeHeight,
        .clipLeft = scan.clipLeft,
        .clipTop = scan.clipTop,
        .clipWidth = scan.clipWidth,
        .clipHeight = scan.clipHeight,
        .observedTick = scan.currentTick,
    });

    if (!monsters) return;
    if (TrackedMonsterLock.test_and_set(std::memory_order_acquire)) {
        ContentionWaits.fetch_add(1U, std::memory_order_relaxed);
        return;
    }
    const AtomicFlagRelease trackedMonsterRelease{TrackedMonsterLock};
    if (TrackedMonsterEpoch != epoch) {
        TrackedMonsters.clear();
        DiscoveryScratch.clear();
        TrackedMonsterCount.store(0U, std::memory_order_release);
        TrackedMonsterEpoch = epoch;
        LastMonsterTableScanTick.store(0U, std::memory_order_release);
    }
    if (ClaimMonsterTableScan(currentTick)) {
        DiscoverClientMonsterTable(scan);
    }
    RefreshTrackedMonsters(scan);
}

__declspec(noinline) void __fastcall HookRenderAutomapUnit(void* unit, void* automapContext) noexcept {
    const auto original = OriginalRenderAutomapUnit;
    if (original == nullptr) return;
    original(unit, automapContext);
    ObserveAutomapUnitAfterNative(unit, automapContext);
}

// RenderAutomapUnit's first 32 bytes as the loader and the automap bridge compare them: the
// game's code, with the call distance at +27 taken from where the function was found (it
// changes when the game's code moves). False when the function was not found.
[[nodiscard]] auto RenderUnitEntryBytes(std::array<std::uint8_t, 32>& out) noexcept -> bool {
    constexpr std::array<std::uint8_t, 32> canonical{
        0x48, 0x89, 0x6C, 0x24, 0x10, 0x57, 0x48, 0x83,
        0xEC, 0x40, 0x48, 0x8B, 0xFA, 0x4C, 0x8D, 0x44,
        0x24, 0x68, 0x48, 0x8D, 0x54, 0x24, 0x60, 0x48,
        0x8B, 0xE9, 0xE8, 0xF1, 0x01, 0x00, 0x00, 0x84};
    return GameSites::ExpectedBytes(GameSites::Table::RenderAutomapUnit, 0U, canonical, out);
}

// True when the automap pass can run (its hook route qualified).
auto ValidateRuntime(const D2RL::PluginContext* context,
        Detail::AutomapHookRoute& hookRoute) noexcept -> bool {
    std::array<std::uint8_t, 32> renderUnitExpected{};
    context->LogInfo("MapSense ESRDIAG1: startup native validation begins; diagnostics never authorize a hook.");
    // The automap pass's game sites (game_patterns.h feature "automap_pass"), found by their
    // bytes at load (game_sites.cpp).
    const bool witnessesMatch = GameSites::Ready(GameSites::Table::Feature_automap_pass);
    const bool routeMatch = RenderUnitEntryBytes(renderUnitExpected)
        && Detail::QualifyAutomapHookRoute(context, renderUnitExpected, hookRoute);
    Detail::DiagnosticReport(context, "AutomapHookRouteAdmission",
        RenderAutomapUnitRva, renderUnitExpected, routeMatch);
    context->LogInfo(witnessesMatch && routeMatch
        ? "MapSense ESRDIAG1: startup native validation PASS."
        : "MapSense ESRDIAG1: startup native validation FAIL; marker hook remains refused.");
    return witnessesMatch && routeMatch;
}

} // namespace

auto InitializeNativeAutomapMarker(
        const D2RL::PluginContext* context,
        bool navigationProjectionDiagnosticsEnabled) noexcept -> bool {
    if (!D2RL::HasContext(context)
        || context->abiVersion != D2RL_PLUGIN_ABI_VERSION
        || context->exeBase == 0) {
        return false;
    }
    if (Active.load(std::memory_order_acquire)) return true;
    Detail::AutomapHookRoute hookRoute{};
    if (!ValidateRuntime(context, hookRoute)) {
        context->LogWarn(
            "MapSense: native automap marker signature or ABI mismatch; marker hook refused.");
        return false;
    }
    if (!BindAutomapProjection(context)) {
        context->LogWarn(
            "MapSense: D2RLoader's OverlayService has no automap positions; labels, markers and navigation stay off.");
        return false;
    }
    if (!UnitReads::Bind(context)) {
        context->LogWarn(
            "MapSense: D2RLoader's UnitService lacks a call MapSense needs; labels, markers and navigation stay off.");
        return false;
    }
    const bool monsters = UnitReads::BindMonsters(context);
    if (monsters) {
        context->LogInfo("MapSense: monster markers read units, stats and MonStats through D2RLoader's UnitService, StatService and DataTableService.");
    } else {
        context->LogWarn(
            "MapSense: D2RLoader's StatService or DataTableService lacks a call MapSense needs; monster markers stay off (objects, POI, missiles and the navigation projection are unaffected).");
    }
    DiagnosticContext = navigationProjectionDiagnosticsEnabled
        ? context
        : nullptr;
    NavigationProjectionDiagnostics.Reset();
    for (auto& buffer : ObservationBuffers) {
        if (buffer.first == nullptr) {
            buffer.first = new (std::nothrow) ObservationChunk{};
        }
        if (buffer.first == nullptr
            || EnsureObservationChunk(
                buffer,
                InitialObservationChunkCount - 1U) == nullptr) {
            context->LogWarn(
                "MapSense: native automap observation reserve could not be allocated; marker hook refused.");
            return false;
        }
        buffer.count.store(0U, std::memory_order_relaxed);
        buffer.writers.store(0U, std::memory_order_relaxed);
        buffer.epoch.store(0U, std::memory_order_relaxed);
    }
    try {
        MarkerCache.clear();
        MarkerCache.reserve(MaximumRecentNativeAutomapMarkers);
        TrackedMonsters.clear();
        TrackedMonsters.reserve(MaximumUnitsPerMonsterTableScan);
        DiscoveryScratch.clear();
        DiscoveryScratch.reserve(MaximumUnitsPerMonsterTableScan);
        DiscoveryUnits.clear();
        DiscoveryUnits.reserve(MaximumUnitsPerMonsterTableScan);
    } catch (...) {
        context->LogWarn(
            "MapSense: renderer marker cache could not be reserved; marker hook refused.");
        return false;
    }
    ActiveObservationState.store(0U, std::memory_order_release);
    PendingObservationBuffer = -1;
    RendererEpoch = 0U;
    LastPurgeTick = 0U;
    TrackedMonsterEpoch = 0U;
    TrackedMonsterLock.clear(std::memory_order_release);
    LARGE_INTEGER performanceFrequency{};
    PerformanceCounterFrequency = QueryPerformanceFrequency(
        &performanceFrequency) != FALSE
        ? performanceFrequency.QuadPart
        : 0;

    const auto missileCollectorAvailable = InitializeNativeAutomapMissile(
        context);
    if (!missileCollectorAvailable) {
        context->LogWarn(
            "MapSense: the native missile source is unavailable; existing marker and navigation features remain active.");
    }
    CollectionEnabled.store(false, std::memory_order_release);
    ImmunityCollectionEnabled.store(false, std::memory_order_release);
    ResetPublishedMarkers(true);

    std::array<std::uint8_t, 32> renderUnitExpected{};
    if (!RenderUnitEntryBytes(renderUnitExpected)
        || !Detail::InstallAutomapHookRoute(context, renderUnitExpected,
            hookRoute, HookRenderAutomapUnit, OriginalRenderAutomapUnit, ObserveAutomapUnitAfterNative)) {
        ShutdownNativeAutomapMissile();
        DiagnosticContext = nullptr;
        context->LogWarn(
            "MapSense: native automap marker hook installation was refused.");
        return false;
    }

    LogContext.store(context, std::memory_order_release);
    MonstersAvailable.store(monsters, std::memory_order_release);
    Active.store(true, std::memory_order_release);
    return true;
}

void ShutdownNativeAutomapMarker() noexcept {
    LogContext.store(nullptr, std::memory_order_release);
    MonstersAvailable.store(false, std::memory_order_release);
    CollectionEnabled.store(false, std::memory_order_release);
    ImmunityCollectionEnabled.store(false, std::memory_order_release);
    Active.store(false, std::memory_order_release);
    Detail::RestoreAutomapHookRoute();
    ShutdownNativeAutomapMissile();
    LevelObservedCallback.store(nullptr, std::memory_order_release);
    LevelObservedUserData.store(nullptr, std::memory_order_release);
    ResetPublishedMarkers(false);
    // D2RLoader restores the inline hook after the unload callback. Keep the
    // trampoline and verified code addresses alive so an in-flight native call
    // can finish and pass through exactly once before the DLL is unmapped.
}

void ResetNativeAutomapMarker() noexcept {
    ResetPublishedMarkers(true);
    ResetNativeAutomapMissile();
}

void InvalidateNativeAutomapMarkerFrame() noexcept {
    ResetPublishedMarkers(false);
    InvalidateNativeAutomapMissileFrame();
}

void InvalidateNativeAutomapLocalPlayerFrame() noexcept {
    LocalPlayerFrameAlive.store(false, std::memory_order_release);
}

auto IsNativeAutomapLocalPlayerFrameAlive() noexcept -> bool {
    return Active.load(std::memory_order_acquire)
        && LocalPlayerFrameAlive.load(std::memory_order_acquire);
}

auto GetNativeNavigationObservationCounters() noexcept
        -> NativeNavigationObservationCounters {
    return {
        .localPlayerPasses = NativeNavigationLocalPlayerPasses.load(
            std::memory_order_relaxed),
        .deadPlayerPasses = NativeNavigationDeadPlayerPasses.load(
            std::memory_order_relaxed),
        .observationAttempts = NativeNavigationObservationAttempts.load(
            std::memory_order_relaxed),
        .levelReadFailures = NativeNavigationLevelReadFailures.load(
            std::memory_order_relaxed),
        .viewportFailures = NativeNavigationViewportFailures.load(
            std::memory_order_relaxed),
        .coordinatedPasses = NativeNavigationCoordinatedPasses.load(
            std::memory_order_relaxed),
        .faults = NativeNavigationFaults.load(std::memory_order_relaxed),
    };
}

auto IsNativeAutomapMonsterScanAvailable() noexcept -> bool {
    return MonstersAvailable.load(std::memory_order_acquire);
}

void SetNativeAutomapMarkerEnabled(bool enabled) noexcept {
    const auto previous = CollectionEnabled.exchange(
        enabled,
        std::memory_order_acq_rel);
    SetNativeAutomapMissileEnabled(enabled);
    if (previous != enabled) ResetPublishedMarkers(false);
}

void SetNativeAutomapImmunityCollectionEnabled(bool enabled) noexcept {
    const auto previous = ImmunityCollectionEnabled.exchange(
        enabled,
        std::memory_order_acq_rel);
    if (previous != enabled) ResetPublishedMarkers(false);
}

void SetNativeAutomapLevelObservedCallback(
        NativeAutomapLevelObservedCallback callback,
        void* userData) noexcept {
    if (callback == nullptr) {
        LevelObservedCallback.store(nullptr, std::memory_order_release);
        LevelObservedUserData.store(nullptr, std::memory_order_release);
        return;
    }
    LevelObservedUserData.store(userData, std::memory_order_release);
    LevelObservedCallback.store(callback, std::memory_order_release);
}

auto AcquireNativeAutomapMarkers(
        std::vector<NativeAutomapMarkerSnapshot>& snapshots,
        bool retainCurrentProjection) noexcept
        -> std::size_t {
    snapshots.clear();
    if (!Active.load(std::memory_order_acquire)
        || !CollectionEnabled.load(std::memory_order_acquire)) {
        return 0U;
    }

    const auto currentTick = static_cast<std::uint64_t>(GetTickCount64());
    if (!retainCurrentProjection && !IsRecent(
            LastAutomapPulseTick.load(std::memory_order_acquire),
            currentTick)) {
        return 0U;
    }

    try {
        const auto epoch = Epoch.load(std::memory_order_acquire);
        if (RendererEpoch != epoch) {
            MarkerCache.clear();
            RendererEpoch = epoch;
            LastPurgeTick = 0U;
            PendingObservationBuffer = -1;
        }

        if (PendingObservationBuffer < 0) {
            const auto activeState = ActiveObservationState.load(
                std::memory_order_acquire);
            const auto next = ObservationBufferIndex(activeState) ^ 1U;
            auto& nextBuffer = ObservationBuffers[next];
            if (nextBuffer.writers.load(std::memory_order_acquire) == 0U) {
                nextBuffer.count.store(0U, std::memory_order_relaxed);
                nextBuffer.epoch.store(epoch, std::memory_order_release);
                const auto sealedState = ActiveObservationState.exchange(
                    NextObservationState(activeState),
                    std::memory_order_acq_rel);
                PendingObservationBuffer = static_cast<std::int32_t>(
                    ObservationBufferIndex(sealedState));
            } else {
                ContentionWaits.fetch_add(1U, std::memory_order_relaxed);
            }
        }

        if (PendingObservationBuffer >= 0) {
            auto& sealed = ObservationBuffers[
                static_cast<std::size_t>(PendingObservationBuffer)];
            if (sealed.writers.load(std::memory_order_acquire) == 0U) {
                std::atomic_thread_fence(std::memory_order_acquire);
                auto remaining = sealed.count.load(std::memory_order_acquire);
                auto* chunk = sealed.first;
                while (remaining != 0U && chunk != nullptr) {
                    const auto chunkCount = std::min(
                        remaining,
                        ObservationsPerChunk);
                    for (std::uint64_t index = 0U;
                            index < chunkCount;
                            ++index) {
                        const auto& marker = chunk->observations[index];
                        if (marker.epoch != epoch
                            || !IsRecent(marker.observedTick, currentTick)) {
                            continue;
                        }
                        const auto existing = MarkerCache.find(marker.unitId);
                        if (existing == MarkerCache.end()) {
                            if (MarkerCache.size()
                                >= MaximumRecentNativeAutomapMarkers) {
                                StorageFailures.fetch_add(
                                    1U,
                                    std::memory_order_relaxed);
                                continue;
                            }
                            MarkerCache.emplace(marker.unitId, marker);
                            MarkersInserted.fetch_add(
                                1U,
                                std::memory_order_relaxed);
                        } else {
                            existing->second = marker;
                            MarkersRefreshed.fetch_add(
                                1U,
                                std::memory_order_relaxed);
                        }
                    }
                    remaining -= chunkCount;
                    chunk = chunk->next.load(std::memory_order_acquire);
                }
                if (remaining != 0U) {
                    StorageFailures.fetch_add(1U, std::memory_order_relaxed);
                }
                PendingObservationBuffer = -1;
            } else {
                ContentionWaits.fetch_add(1U, std::memory_order_relaxed);
            }
        }

        if (!retainCurrentProjection
            && (LastPurgeTick == 0U || currentTick < LastPurgeTick
            || (currentTick - LastPurgeTick)
                >= MarkerLifetimeMilliseconds)) {
            std::uint64_t expired{};
            for (auto iterator = MarkerCache.begin();
                    iterator != MarkerCache.end();) {
                const auto& marker = iterator->second;
                if (marker.epoch != epoch
                    || !IsRecent(marker.observedTick, currentTick)) {
                    iterator = MarkerCache.erase(iterator);
                    ++expired;
                } else {
                    ++iterator;
                }
            }
            if (expired != 0U) {
                MarkersExpired.fetch_add(expired, std::memory_order_relaxed);
            }
            LastPurgeTick = currentTick;
        }

        if (Epoch.load(std::memory_order_acquire) != epoch) {
            MarkerCache.clear();
            TrackedMarkerCount.store(0U, std::memory_order_release);
            return 0U;
        }

        snapshots.reserve(MarkerCache.size());
        const auto sequence = PublishedSequence.load(
            std::memory_order_acquire);
        for (const auto& [unitId, marker] : MarkerCache) {
            if (marker.epoch != epoch
                || (!retainCurrentProjection
                    && !IsRecent(marker.observedTick, currentTick))) {
                continue;
            }
            snapshots.push_back(NativeAutomapMarkerSnapshot{
                .unitId = unitId,
                .classId = marker.classId,
                .superUniqueIndex = marker.superUniqueIndex,
                .x = marker.x,
                .y = marker.y,
                .nativeWidth = marker.nativeWidth,
                .nativeHeight = marker.nativeHeight,
                .rank = marker.rank,
                .immunityMask = marker.immunityMask,
                .epoch = marker.epoch,
                .sequence = sequence,
            });
            UpdateMaximum(
                MaximumPublishedDistanceSquared,
                marker.distanceSquared);
        }
        TrackedMarkerCount.store(
            static_cast<std::uint64_t>(snapshots.size()),
            std::memory_order_release);
        return snapshots.size();
    } catch (...) {
        snapshots.clear();
        StorageFailures.fetch_add(1U, std::memory_order_relaxed);
        return 0U;
    }
}

auto AcquireNativeAutomapViewport(
        NativeAutomapViewportSnapshot& snapshot,
        bool retainCurrentProjection) noexcept -> bool {
    snapshot = {};
    if (!Active.load(std::memory_order_acquire)
        || NativeAutomapViewportLock.test_and_set(
            std::memory_order_acquire)) {
        return false;
    }
    {
        const AtomicFlagRelease viewportRelease{NativeAutomapViewportLock};
        snapshot = PublishedNativeAutomapViewport;
    }

    const auto epoch = Epoch.load(std::memory_order_acquire);
    const auto currentTick = static_cast<std::uint64_t>(GetTickCount64());
    NativeAutomapClipBounds clipBounds{};
    if (snapshot.epoch != epoch
        || (!retainCurrentProjection
            && !IsRecent(snapshot.observedTick, currentTick))
        || !TryResolveNativeAutomapClipBounds(snapshot, clipBounds)) {
        snapshot = {};
        return false;
    }
    return true;
}

auto WantsNativeAutomapMarkerFrame(
        bool retainCurrentProjection) noexcept -> bool {
    if (!Active.load(std::memory_order_acquire)
        || !CollectionEnabled.load(std::memory_order_acquire)) {
        return false;
    }
    if (retainCurrentProjection) {
        return LastAutomapPulseTick.load(std::memory_order_acquire) != 0U;
    }
    const auto currentTick = static_cast<std::uint64_t>(GetTickCount64());
    if (!IsRecent(
            LastAutomapPulseTick.load(std::memory_order_acquire),
            currentTick)) {
        return false;
    }
    // A recent native automap pulse is sufficient. This also lets the
    // renderer rotate the buffers immediately after an epoch reset, before
    // the first marker of the new gameplay epoch is published.
    return true;
}

auto GetNativeAutomapMarkerCounters() noexcept
        -> NativeAutomapMarkerCounters {
    return {
        .automapPulses = AutomapPulses.load(std::memory_order_relaxed),
        .monsterTableScans = MonsterTableScans.load(
            std::memory_order_relaxed),
        .monsterPositionRefreshes = MonsterPositionRefreshes.load(
            std::memory_order_relaxed),
        .trackedCurrent = TrackedMonsterCount.load(
            std::memory_order_relaxed),
        .trackedIdsResolved = TrackedIdsResolved.load(
            std::memory_order_relaxed),
        .trackedIdsMissing = TrackedIdsMissing.load(
            std::memory_order_relaxed),
        .monsterTraversalLimits = MonsterTraversalLimits.load(
            std::memory_order_relaxed),
        .unitsObserved = UnitsObserved.load(std::memory_order_relaxed),
        .monstersObserved = MonstersObserved.load(std::memory_order_relaxed),
        .modeRejected = ModeRejected.load(std::memory_order_relaxed),
        .unitFlagRejected = UnitFlagRejected.load(
            std::memory_order_relaxed),
        .classRejected = ClassRejected.load(
            std::memory_order_relaxed),
        .alignmentRejected = AlignmentRejected.load(
            std::memory_order_relaxed),
        .metadataFaults = MetadataFaults.load(
            std::memory_order_relaxed),
        .hostilesObserved = HostilesObserved.load(
            std::memory_order_relaxed),
        .hostilesThrough80 = HostilesThrough80.load(
            std::memory_order_relaxed),
        .hostilesFrom81Through140 = HostilesFrom81Through140.load(
            std::memory_order_relaxed),
        .hostilesFrom141Through220 = HostilesFrom141Through220.load(
            std::memory_order_relaxed),
        .hostilesBeyond220 = HostilesBeyond220.load(
            std::memory_order_relaxed),
        .projectionRejected = ProjectionRejected.load(
            std::memory_order_relaxed),
        .nativeClipRejected = NativeClipRejected.load(
            std::memory_order_relaxed),
        .acceptedThrough80 = AcceptedByDistanceBand[0].load(
            std::memory_order_relaxed),
        .acceptedFrom81Through140 = AcceptedByDistanceBand[1].load(
            std::memory_order_relaxed),
        .acceptedFrom141Through220 = AcceptedByDistanceBand[2].load(
            std::memory_order_relaxed),
        .acceptedBeyond220 = AcceptedByDistanceBand[3].load(
            std::memory_order_relaxed),
        .clipRejectedThrough80 = ClipRejectedByDistanceBand[0].load(
            std::memory_order_relaxed),
        .clipRejectedFrom81Through140 = ClipRejectedByDistanceBand[1].load(
            std::memory_order_relaxed),
        .clipRejectedFrom141Through220 = ClipRejectedByDistanceBand[2].load(
            std::memory_order_relaxed),
        .clipRejectedBeyond220 = ClipRejectedByDistanceBand[3].load(
            std::memory_order_relaxed),
        .candidatesAccepted = CandidatesAccepted.load(
            std::memory_order_relaxed),
        .markersInserted = MarkersInserted.load(
            std::memory_order_relaxed),
        .markersRefreshed = MarkersRefreshed.load(
            std::memory_order_relaxed),
        .markersExpired = MarkersExpired.load(
            std::memory_order_relaxed),
        .freshMarkers = TrackedMarkerCount.load(
            std::memory_order_relaxed),
        .contentionWaits = ContentionWaits.load(
            std::memory_order_relaxed),
        .storageFailures = StorageFailures.load(
            std::memory_order_relaxed),
        .accessFaults = AccessFaults.load(std::memory_order_relaxed),
        .maximumDiscoveryMicroseconds = MaximumDiscoveryMicroseconds.load(
            std::memory_order_relaxed),
        .totalDiscoveryMicroseconds = TotalDiscoveryMicroseconds.load(
            std::memory_order_relaxed),
        .discoveryTimingSamples = DiscoveryTimingSamples.load(
            std::memory_order_relaxed),
        .maximumRefreshMicroseconds = MaximumRefreshMicroseconds.load(
            std::memory_order_relaxed),
        .totalRefreshMicroseconds = TotalRefreshMicroseconds.load(
            std::memory_order_relaxed),
        .refreshTimingSamples = RefreshTimingSamples.load(
            std::memory_order_relaxed),
        .maximumHostileDistance = DistanceFromSquared(
            MaximumHostileDistanceSquared.load(std::memory_order_relaxed)),
        .maximumAcceptedDistance = DistanceFromSquared(
            MaximumAcceptedDistanceSquared.load(std::memory_order_relaxed)),
        .maximumPublishedDistance = DistanceFromSquared(
            MaximumPublishedDistanceSquared.load(std::memory_order_relaxed)),
    };
}

} // namespace RuffnecKk::MapSense
