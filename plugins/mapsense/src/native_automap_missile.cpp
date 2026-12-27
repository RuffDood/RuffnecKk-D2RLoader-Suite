#include "native_automap_missile.hpp"
#include "automap_projection.hpp"
#include "unit_reads.hpp"

#include <D2RLPlugin/api.h>

#include <windows.h>

#include <RuffnecKk/seh_call.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <vector>

namespace RuffnecKk::MapSense {
namespace {

constexpr std::uint32_t FrameSlotCount = 3U;

enum class FrameSlotState : std::uint8_t {
    Free,
    Writing,
    Published,
    Reading,
};

struct NativePoint final {
    std::int32_t x{};
    std::int32_t y{};
};

struct MissileFrameSlot final {
    std::array<NativeAutomapMissileSnapshot, MaximumNativeAutomapMissiles>
        snapshots{};
    std::atomic<FrameSlotState> state{FrameSlotState::Free};
    Detail::NativeMissileIdentitySet<
        NativeMissileIdentityTableCapacity,
        MaximumNativeAutomapMissiles> identities{};
    std::size_t count{};
    std::size_t clientCount{};
    std::size_t serverCount{};
    std::uint64_t observedTick{};
    std::uint64_t epoch{};
    std::uint64_t sequence{};
};

// One missile copied from UnitService. A walk copies its missiles before any other service call.
struct MissileUnit final {
    std::uint32_t unitId{};
    std::uint32_t classId{};
    std::uint32_t x{};
    std::uint32_t y{};
    std::uint32_t preciseX{};
    std::uint32_t preciseY{};
};

struct MissileWalk final {
    std::vector<MissileUnit>* units{};
    bool limitReached{};
};

const D2RL::PluginContext* Context{};
const D2RL::ThreadService* Threads{};
D2RL::Threads::CallbackHandle HostFrameHandle{D2RL::Threads::InvalidCallbackHandle};

// The host copy of the missiles can only be read on the host game thread. A host frame callback
// copies it into HostScratch and publishes it in HostUnits; the automap pass copies it to HostRead.
// Without a new host frame (the game is paused) nothing in the host game moves, so the last copy
// stays right until the epoch changes with the session, the level or the setting, or the map was
// not drawn for a while.
std::vector<MissileUnit> ClientUnits; // UI thread
std::vector<MissileUnit> HostRead;    // UI thread
std::vector<MissileUnit> HostScratch; // host game thread
SRWLOCK HostUnitsLock = SRWLOCK_INIT;
std::vector<MissileUnit> HostUnits;   // HostUnitsLock
std::uint64_t HostUnitsEpoch{};       // HostUnitsLock; 0: none
// The host copy is only made while the automap is drawn.
std::atomic<std::uint64_t> LastPassTick{};

std::atomic_bool Active{};
std::atomic_bool CollectionEnabled{};
std::atomic<std::uint64_t> Epoch{1U};
std::atomic<std::uint64_t> PublishedSequence{};
std::atomic<std::int32_t> PublishedFrame{-1};
std::array<MissileFrameSlot, FrameSlotCount> FrameSlots{};
std::int64_t PerformanceCounterFrequency{};

std::atomic<std::uint64_t> AutomapPulses{};
std::atomic<std::uint64_t> ClientTableScans{};
std::atomic<std::uint64_t> ServerTableScans{};
std::atomic<std::uint64_t> TraversalLimits{};
std::atomic<std::uint64_t> UnitsObserved{};
std::atomic<std::uint64_t> ClientUnitsObserved{};
std::atomic<std::uint64_t> ServerUnitsObserved{};
std::atomic<std::uint64_t> InvalidUnitIds{};
std::atomic<std::uint64_t> InvalidClassIds{};
std::atomic<std::uint64_t> PathRejected{};
std::atomic<std::uint64_t> ProjectionRejected{};
std::atomic<std::uint64_t> NativeClipRejected{};
std::atomic<std::uint64_t> DuplicatesSuppressed{};
std::atomic<std::uint64_t> ClientPreferredDuplicates{};
std::atomic<std::uint64_t> ClassConflictsRejected{};
std::atomic<std::uint64_t> FramesPublished{};
std::atomic<std::uint64_t> MissilesPublished{};
std::atomic<std::uint64_t> ClientMissilesPublished{};
std::atomic<std::uint64_t> ServerMissilesPublished{};
std::atomic<std::uint64_t> WriterContentionDrops{};
std::atomic<std::uint64_t> ReaderContentionDrops{};
std::atomic<std::uint64_t> AccessFaults{};
std::atomic<std::uint64_t> MaximumScanMicroseconds{};
std::atomic<std::uint64_t> TotalScanMicroseconds{};
std::atomic<std::uint64_t> ScanTimingSamples{};
std::atomic<std::uint64_t> CurrentPublished{};
std::atomic<std::uint64_t> CurrentClientPublished{};
std::atomic<std::uint64_t> CurrentServerPublished{};

static_assert(FrameSlotCount >= 3U);
static_assert(std::is_trivially_copyable_v<NativeAutomapMissileSnapshot>);
static_assert(std::is_standard_layout_v<NativeAutomapMissileSnapshot>);
static_assert(sizeof(NativeAutomapMissileSnapshot) == 56U);

[[nodiscard]] auto PerformanceCounterMicroseconds() noexcept
        -> std::uint64_t {
    LARGE_INTEGER counter{};
    if (PerformanceCounterFrequency <= 0
        || QueryPerformanceCounter(&counter) == FALSE
        || counter.QuadPart < 0) {
        return 0U;
    }
    const auto wholeSeconds = counter.QuadPart / PerformanceCounterFrequency;
    const auto remainder = counter.QuadPart % PerformanceCounterFrequency;
    return static_cast<std::uint64_t>(wholeSeconds) * UINT64_C(1000000)
        + static_cast<std::uint64_t>(
            (remainder * INT64_C(1000000))
                / PerformanceCounterFrequency);
}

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

void ResetCounters() noexcept {
    AutomapPulses.store(0U, std::memory_order_relaxed);
    ClientTableScans.store(0U, std::memory_order_relaxed);
    ServerTableScans.store(0U, std::memory_order_relaxed);
    TraversalLimits.store(0U, std::memory_order_relaxed);
    UnitsObserved.store(0U, std::memory_order_relaxed);
    ClientUnitsObserved.store(0U, std::memory_order_relaxed);
    ServerUnitsObserved.store(0U, std::memory_order_relaxed);
    InvalidUnitIds.store(0U, std::memory_order_relaxed);
    InvalidClassIds.store(0U, std::memory_order_relaxed);
    PathRejected.store(0U, std::memory_order_relaxed);
    ProjectionRejected.store(0U, std::memory_order_relaxed);
    NativeClipRejected.store(0U, std::memory_order_relaxed);
    DuplicatesSuppressed.store(0U, std::memory_order_relaxed);
    ClientPreferredDuplicates.store(0U, std::memory_order_relaxed);
    ClassConflictsRejected.store(0U, std::memory_order_relaxed);
    FramesPublished.store(0U, std::memory_order_relaxed);
    MissilesPublished.store(0U, std::memory_order_relaxed);
    ClientMissilesPublished.store(0U, std::memory_order_relaxed);
    ServerMissilesPublished.store(0U, std::memory_order_relaxed);
    WriterContentionDrops.store(0U, std::memory_order_relaxed);
    ReaderContentionDrops.store(0U, std::memory_order_relaxed);
    AccessFaults.store(0U, std::memory_order_relaxed);
    MaximumScanMicroseconds.store(0U, std::memory_order_relaxed);
    TotalScanMicroseconds.store(0U, std::memory_order_relaxed);
    ScanTimingSamples.store(0U, std::memory_order_relaxed);
    CurrentPublished.store(0U, std::memory_order_relaxed);
    CurrentClientPublished.store(0U, std::memory_order_relaxed);
    CurrentServerPublished.store(0U, std::memory_order_relaxed);
}

void ReleasePublishedSlot(std::int32_t index) noexcept {
    if (index < 0
        || static_cast<std::uint32_t>(index) >= FrameSlotCount) {
        return;
    }
    auto expected = FrameSlotState::Published;
    (void)FrameSlots[static_cast<std::size_t>(index)]
        .state.compare_exchange_strong(
            expected,
            FrameSlotState::Free,
            std::memory_order_acq_rel,
            std::memory_order_acquire);
}

void InvalidatePublishedFrame() noexcept {
    Epoch.fetch_add(1U, std::memory_order_acq_rel);
    const auto previous = PublishedFrame.exchange(
        -1,
        std::memory_order_acq_rel);
    ReleasePublishedSlot(previous);
    CurrentPublished.store(0U, std::memory_order_release);
    CurrentClientPublished.store(0U, std::memory_order_release);
    CurrentServerPublished.store(0U, std::memory_order_release);
}

[[nodiscard]] auto ClaimWriteSlot() noexcept -> std::int32_t {
    for (std::uint32_t index = 0U; index < FrameSlotCount; ++index) {
        auto expected = FrameSlotState::Free;
        if (FrameSlots[index].state.compare_exchange_strong(
                expected,
                FrameSlotState::Writing,
                std::memory_order_acq_rel,
                std::memory_order_acquire)) {
            return static_cast<std::int32_t>(index);
        }
    }
    WriterContentionDrops.fetch_add(1U, std::memory_order_relaxed);
    return -1;
}

void ReleaseReadSlot(std::int32_t index) noexcept {
    if (index < 0
        || static_cast<std::uint32_t>(index) >= FrameSlotCount) {
        return;
    }
    auto& slot = FrameSlots[static_cast<std::size_t>(index)];
    if (PublishedFrame.load(std::memory_order_acquire) == index) {
        slot.state.store(FrameSlotState::Published, std::memory_order_release);
        if (PublishedFrame.load(std::memory_order_acquire) != index) {
            auto expected = FrameSlotState::Published;
            (void)slot.state.compare_exchange_strong(
                expected,
                FrameSlotState::Free,
                std::memory_order_acq_rel,
                std::memory_order_acquire);
        }
        return;
    }
    slot.state.store(FrameSlotState::Free, std::memory_order_release);
}

[[nodiscard]] auto ClaimPublishedSlot() noexcept -> std::int32_t {
    for (std::uint32_t attempt = 0U; attempt < FrameSlotCount; ++attempt) {
        const auto index = PublishedFrame.load(std::memory_order_acquire);
        if (index < 0
            || static_cast<std::uint32_t>(index) >= FrameSlotCount) {
            return -1;
        }
        auto expected = FrameSlotState::Published;
        if (FrameSlots[static_cast<std::size_t>(index)]
                .state.compare_exchange_strong(
                    expected,
                    FrameSlotState::Reading,
                    std::memory_order_acq_rel,
                    std::memory_order_acquire)) {
            return index;
        }
    }
    ReaderContentionDrops.fetch_add(1U, std::memory_order_relaxed);
    return -1;
}

enum class NativeMissileTableSource : std::uint8_t {
    Client,
    Server,
};

void CountDuplicateIdentity(
        NativeMissileTableSource source,
        Detail::NativeMissileIdentityResult result) noexcept {
    if (result != Detail::NativeMissileIdentityResult::DuplicateClient
        && result != Detail::NativeMissileIdentityResult::DuplicateServer) {
        return;
    }
    DuplicatesSuppressed.fetch_add(1U, std::memory_order_relaxed);
    if (source == NativeMissileTableSource::Server
        && result == Detail::NativeMissileIdentityResult::DuplicateClient) {
        ClientPreferredDuplicates.fetch_add(1U, std::memory_order_relaxed);
    }
}

auto CopyMissile(const D2RL::PluginContext*, const D2RL::Units::UnitInfo* unit, void* data) noexcept
        -> D2RL::Units::Visit {
    auto& walk = *static_cast<MissileWalk*>(data);
    if (walk.units->size() >= MaximumNativeAutomapMissiles) {
        walk.limitReached = true;
        return D2RL::Units::Visit::Stop;
    }
    walk.units->push_back({ // reserved at load
        .unitId = unit->identity.id,
        .classId = unit->identity.classId,
        .x = unit->x,
        .y = unit->y,
        .preciseX = unit->preciseX,
        .preciseY = unit->preciseY,
    });
    return D2RL::Units::Visit::Continue;
}

// Copies every missile of the calling side: the client copy on the UI thread, the host copy on the
// host game thread.
[[nodiscard]] auto CopyMissiles(std::vector<MissileUnit>& units, NativeMissileTableSource source) noexcept
        -> bool {
    const auto host = source == NativeMissileTableSource::Server;
    (host ? ServerTableScans : ClientTableScans).fetch_add(1U, std::memory_order_relaxed);
    units.clear();
    MissileWalk walk{.units = &units};
    if (!UnitReads::ForEach(D2RL::Units::KindMissile, CopyMissile, &walk)) {
        AccessFaults.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    if (walk.limitReached) {
        TraversalLimits.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    UnitsObserved.fetch_add(units.size(), std::memory_order_relaxed);
    (host ? ServerUnitsObserved : ClientUnitsObserved)
        .fetch_add(units.size(), std::memory_order_relaxed);
    return true;
}

void __cdecl OnHostFrame(const D2RL::PluginContext*, const D2RL::Threads::HostFrameEvent*, void*) noexcept {
    if (!Active.load(std::memory_order_acquire)
        || !CollectionEnabled.load(std::memory_order_acquire)) {
        return;
    }
    const auto lastPass = LastPassTick.load(std::memory_order_acquire);
    if (lastPass == 0U
        || static_cast<std::uint64_t>(GetTickCount64())
            > lastPass + NativeAutomapMissileLifetimeMilliseconds) {
        return;
    }
    const auto epoch = Epoch.load(std::memory_order_acquire);
    const auto complete = CopyMissiles(HostScratch, NativeMissileTableSource::Server);
    AcquireSRWLockExclusive(&HostUnitsLock);
    HostUnits.swap(HostScratch);
    HostUnitsEpoch = complete ? epoch : 0U;
    ReleaseSRWLockExclusive(&HostUnitsLock);
}

[[nodiscard]] auto AddMissiles(
        const std::vector<MissileUnit>& units,
        NativeMissileTableSource source,
        const NativeAutomapMissilePlayerPass& pass,
        MissileFrameSlot& frame,
        std::size_t& published,
        std::size_t& sourcePublished,
        std::uint64_t scanEpoch,
        std::uint64_t sequence) noexcept -> bool {
    using enum Detail::NativeMissileIdentityResult;
    constexpr std::uint32_t MaximumSubtile = (std::numeric_limits<std::uint16_t>::max)();
    for (const auto& unit : units) {
        const auto classId = static_cast<std::int32_t>(unit.classId);
        if (unit.unitId == UINT32_MAX) {
            InvalidUnitIds.fetch_add(1U, std::memory_order_relaxed);
            continue;
        }
        if (classId < 0) {
            InvalidClassIds.fetch_add(1U, std::memory_order_relaxed);
            continue;
        }
        const auto existing = frame.identities.Find(unit.unitId, classId);
        if (existing == DuplicateClient || existing == DuplicateServer) {
            CountDuplicateIdentity(source, existing);
            continue;
        }
        if (existing == ClassConflict) {
            ClassConflictsRejected.fetch_add(1U, std::memory_order_relaxed);
            continue;
        }
        if (existing != Missing) {
            TraversalLimits.fetch_add(1U, std::memory_order_relaxed);
            return false;
        }
        if ((unit.x == 0U && unit.y == 0U) || unit.x > MaximumSubtile || unit.y > MaximumSubtile) {
            PathRejected.fetch_add(1U, std::memory_order_relaxed);
            continue;
        }
        const auto client = Detail::ClientFromPreciseSubtile(unit.preciseX, unit.preciseY);
        NativePoint projected{};
        if (!ProjectClientToAutomap(
                *pass.automapFrame, client.x, client.y, projected.x, projected.y)) {
            ProjectionRejected.fetch_add(1U, std::memory_order_relaxed);
            continue;
        }
        if (projected.x < pass.clipLeft || projected.y < pass.clipTop
            || static_cast<std::int64_t>(projected.x)
                >= static_cast<std::int64_t>(pass.clipLeft) + pass.clipWidth
            || static_cast<std::int64_t>(projected.y)
                >= static_cast<std::int64_t>(pass.clipTop) + pass.clipHeight) {
            NativeClipRejected.fetch_add(1U, std::memory_order_relaxed);
            continue;
        }
        if (published >= frame.snapshots.size()
            || frame.identities.Insert(
                   unit.unitId, classId, source == NativeMissileTableSource::Server)
                != Inserted) {
            TraversalLimits.fetch_add(1U, std::memory_order_relaxed);
            return false;
        }
        frame.snapshots[published++] = {
            .unitId = unit.unitId,
            .classId = classId,
            .x = projected.x,
            .y = projected.y,
            .worldSubtileX = static_cast<std::uint16_t>(unit.x),
            .worldSubtileY = static_cast<std::uint16_t>(unit.y),
            .playerSubtileX = pass.playerSubtileX,
            .playerSubtileY = pass.playerSubtileY,
            .nativeWidth = pass.nativeWidth,
            .nativeHeight = pass.nativeHeight,
            .observedTick = pass.observedTick,
            .epoch = scanEpoch,
            .sequence = sequence,
        };
        ++sourcePublished;
    }
    return true;
}

} // namespace

auto IsNativeAutomapMissileCollectorActive() noexcept -> bool {
    return Active.load(std::memory_order_acquire);
}

auto InitializeNativeAutomapMissile(
        const D2RL::PluginContext* context) noexcept -> bool {
    if (!D2RL::HasContext(context)
        || context->abiVersion != D2RL_PLUGIN_ABI_VERSION
        || context->exeBase == 0U) {
        return false;
    }
    if (Active.load(std::memory_order_acquire)) return true;
    try {
        for (auto* const units : {&ClientUnits, &HostRead, &HostScratch, &HostUnits}) {
            units->clear();
            units->reserve(MaximumNativeAutomapMissiles);
        }
    } catch (...) {
        context->LogWarn("MapSense: no memory for the missile copies; missile markers stay off.");
        return false;
    }
    HostUnitsEpoch = 0U;
    LastPassTick.store(0U, std::memory_order_relaxed);

    for (auto& slot : FrameSlots) {
        slot.identities.Reset();
        slot.count = 0U;
        slot.clientCount = 0U;
        slot.serverCount = 0U;
        slot.observedTick = 0U;
        slot.epoch = 0U;
        slot.sequence = 0U;
        slot.state.store(FrameSlotState::Free, std::memory_order_relaxed);
    }
    PublishedFrame.store(-1, std::memory_order_relaxed);
    PublishedSequence.store(0U, std::memory_order_relaxed);
    Epoch.store(1U, std::memory_order_relaxed);
    CollectionEnabled.store(false, std::memory_order_relaxed);
    ResetCounters();

    LARGE_INTEGER performanceFrequency{};
    PerformanceCounterFrequency = QueryPerformanceFrequency(
        &performanceFrequency) != FALSE
        ? performanceFrequency.QuadPart
        : 0;
    Context = context;
    Threads = nullptr;
    HostFrameHandle = D2RL::Threads::InvalidCallbackHandle;
    Active.store(true, std::memory_order_release);
    const D2RL::ThreadService* threads{};
    if (context->QueryService(&threads) == D2RL::ServiceQueryResult::Success
        && D2RL::HasThreadServiceField(threads, D2RL::ThreadServiceUnregisterCallbackFieldEnd)
        && threads->registerHostFrameCallback != nullptr
        && threads->unregisterCallback != nullptr) {
        D2RL::Threads::HostFrameCallbackRegistration registration{};
        registration.structSize = D2RL::Threads::HostFrameCallbackRegistrationSize;
        registration.everyFrames = 1U;
        registration.callback = OnHostFrame;
        if (threads->registerHostFrameCallback(context, &registration, &HostFrameHandle)
            == D2RL::Threads::Result::Success) {
            Threads = threads;
        }
    }
    if (Threads == nullptr) {
        context->LogWarn(
            "MapSense: D2RLoader gave no host frame callback; missile markers show only the missiles this client draws.");
    }
    return true;
}

void ShutdownNativeAutomapMissile() noexcept {
    CollectionEnabled.store(false, std::memory_order_release);
    Active.store(false, std::memory_order_release);
    // Waits for a running host frame callback.
    if (Threads != nullptr) (void)Threads->unregisterCallback(Context, HostFrameHandle);
    Threads = nullptr;
    HostFrameHandle = D2RL::Threads::InvalidCallbackHandle;
    InvalidatePublishedFrame();
}

void ResetNativeAutomapMissile() noexcept {
    InvalidatePublishedFrame();
}

void InvalidateNativeAutomapMissileFrame() noexcept {
    InvalidatePublishedFrame();
}

void SetNativeAutomapMissileEnabled(bool enabled) noexcept {
    const auto previous = CollectionEnabled.exchange(
        enabled,
        std::memory_order_acq_rel);
    if (previous != enabled) InvalidatePublishedFrame();
}

void ObserveNativeAutomapMissilePlayerPass(
        const NativeAutomapMissilePlayerPass& pass) noexcept {
    if (!Active.load(std::memory_order_acquire)
        || !CollectionEnabled.load(std::memory_order_acquire)
        || pass.automapFrame == nullptr
        || pass.nativeWidth <= 0 || pass.nativeHeight <= 0
        || pass.clipWidth <= 0 || pass.clipHeight <= 0
        || pass.observedTick == 0U) {
        return;
    }

    AutomapPulses.fetch_add(1U, std::memory_order_relaxed);
    const auto previousPass = LastPassTick.exchange(pass.observedTick, std::memory_order_acq_rel);
    if (previousPass == 0U || pass.observedTick < previousPass
        || pass.observedTick - previousPass > NativeAutomapMissileLifetimeMilliseconds) {
        // The host frames stopped copying while the map was not drawn.
        AcquireSRWLockExclusive(&HostUnitsLock);
        HostUnitsEpoch = 0U;
        ReleaseSRWLockExclusive(&HostUnitsLock);
    }
    const auto writeIndex = ClaimWriteSlot();
    if (writeIndex < 0) return;
    auto& frame = FrameSlots[static_cast<std::size_t>(writeIndex)];
    const auto scanEpoch = Epoch.load(std::memory_order_acquire);
    const auto sequence = PublishedSequence.fetch_add(
        1U,
        std::memory_order_acq_rel) + 1U;
    const auto started = PerformanceCounterMicroseconds();
    std::size_t published{};
    std::size_t clientPublished{};
    std::size_t serverPublished{};
    bool complete = true;
    frame.identities.Reset();

    if (!RuffnecKk::SehCall([&] {
            complete = CopyMissiles(ClientUnits, NativeMissileTableSource::Client)
                && AddMissiles(ClientUnits, NativeMissileTableSource::Client, pass, frame,
                    published, clientPublished, scanEpoch, sequence);
            if (!complete) return;
            HostRead.clear();
            AcquireSRWLockShared(&HostUnitsLock);
            if (HostUnitsEpoch == scanEpoch) {
                HostRead.assign(HostUnits.begin(), HostUnits.end()); // reserved at load
            }
            ReleaseSRWLockShared(&HostUnitsLock);
            complete = AddMissiles(HostRead, NativeMissileTableSource::Server, pass, frame,
                published, serverPublished, scanEpoch, sequence);
        })) {
        AccessFaults.fetch_add(1U, std::memory_order_relaxed);
        complete = false;
    }

    const auto finished = PerformanceCounterMicroseconds();
    if (started != 0U && finished >= started) {
        const auto elapsed = finished - started;
        UpdateMaximum(MaximumScanMicroseconds, elapsed);
        TotalScanMicroseconds.fetch_add(elapsed, std::memory_order_relaxed);
        ScanTimingSamples.fetch_add(1U, std::memory_order_relaxed);
    }

    if (!complete
        || scanEpoch != Epoch.load(std::memory_order_acquire)
        || !Active.load(std::memory_order_acquire)
        || !CollectionEnabled.load(std::memory_order_acquire)) {
        frame.count = 0U;
        frame.clientCount = 0U;
        frame.serverCount = 0U;
        frame.state.store(FrameSlotState::Free, std::memory_order_release);
        return;
    }

    frame.count = published;
    frame.clientCount = clientPublished;
    frame.serverCount = serverPublished;
    frame.observedTick = pass.observedTick;
    frame.epoch = scanEpoch;
    frame.sequence = sequence;
    frame.state.store(FrameSlotState::Published, std::memory_order_release);
    const auto previous = PublishedFrame.exchange(
        writeIndex,
        std::memory_order_acq_rel);
    ReleasePublishedSlot(previous);
    FramesPublished.fetch_add(1U, std::memory_order_relaxed);
    MissilesPublished.fetch_add(
        static_cast<std::uint64_t>(published),
        std::memory_order_relaxed);
    ClientMissilesPublished.fetch_add(
        static_cast<std::uint64_t>(clientPublished),
        std::memory_order_relaxed);
    ServerMissilesPublished.fetch_add(
        static_cast<std::uint64_t>(serverPublished),
        std::memory_order_relaxed);
    CurrentPublished.store(
        static_cast<std::uint64_t>(published),
        std::memory_order_release);
    CurrentClientPublished.store(
        static_cast<std::uint64_t>(clientPublished),
        std::memory_order_release);
    CurrentServerPublished.store(
        static_cast<std::uint64_t>(serverPublished),
        std::memory_order_release);
}

auto AcquireNativeAutomapMissiles(
        std::vector<NativeAutomapMissileSnapshot>& snapshots) noexcept
        -> std::size_t {
    snapshots.clear();
    if (!Active.load(std::memory_order_acquire)
        || !CollectionEnabled.load(std::memory_order_acquire)) {
        return 0U;
    }
    const auto readIndex = ClaimPublishedSlot();
    if (readIndex < 0) return 0U;
    auto& frame = FrameSlots[static_cast<std::size_t>(readIndex)];
    const auto currentTick = static_cast<std::uint64_t>(GetTickCount64());
    const auto currentEpoch = Epoch.load(std::memory_order_acquire);
    if (!Detail::IsNativeAutomapMissileSnapshotFresh(
            frame.observedTick,
            currentTick,
            frame.epoch,
            currentEpoch)
        || frame.count > frame.snapshots.size()) {
        ReleaseReadSlot(readIndex);
        return 0U;
    }

    try {
        snapshots.assign(
            frame.snapshots.begin(),
            frame.snapshots.begin()
                + static_cast<std::ptrdiff_t>(frame.count));
    } catch (...) {
        snapshots.clear();
        ReaderContentionDrops.fetch_add(1U, std::memory_order_relaxed);
    }
    ReleaseReadSlot(readIndex);
    return snapshots.size();
}

auto WantsNativeAutomapMissileFrame() noexcept -> bool {
    if (!Active.load(std::memory_order_acquire)
        || !CollectionEnabled.load(std::memory_order_acquire)
        || PublishedFrame.load(std::memory_order_acquire) < 0) {
        return false;
    }
    const auto index = ClaimPublishedSlot();
    if (index < 0) return false;
    const auto& frame = FrameSlots[static_cast<std::size_t>(index)];
    const auto wants = frame.count != 0U
        && Detail::IsNativeAutomapMissileSnapshotFresh(
            frame.observedTick,
            static_cast<std::uint64_t>(GetTickCount64()),
            frame.epoch,
            Epoch.load(std::memory_order_acquire));
    ReleaseReadSlot(index);
    return wants;
}

auto GetNativeAutomapMissileCounters() noexcept
        -> NativeAutomapMissileCounters {
    return {
        .automapPulses = AutomapPulses.load(std::memory_order_relaxed),
        .clientTableScans = ClientTableScans.load(std::memory_order_relaxed),
        .serverTableScans = ServerTableScans.load(std::memory_order_relaxed),
        .traversalLimits = TraversalLimits.load(std::memory_order_relaxed),
        .unitsObserved = UnitsObserved.load(std::memory_order_relaxed),
        .clientUnitsObserved = ClientUnitsObserved.load(
            std::memory_order_relaxed),
        .serverUnitsObserved = ServerUnitsObserved.load(
            std::memory_order_relaxed),
        .invalidUnitIds = InvalidUnitIds.load(std::memory_order_relaxed),
        .invalidClassIds = InvalidClassIds.load(std::memory_order_relaxed),
        .pathRejected = PathRejected.load(std::memory_order_relaxed),
        .projectionRejected = ProjectionRejected.load(
            std::memory_order_relaxed),
        .nativeClipRejected = NativeClipRejected.load(
            std::memory_order_relaxed),
        .duplicatesSuppressed = DuplicatesSuppressed.load(
            std::memory_order_relaxed),
        .clientPreferredDuplicates = ClientPreferredDuplicates.load(
            std::memory_order_relaxed),
        .classConflictsRejected = ClassConflictsRejected.load(
            std::memory_order_relaxed),
        .framesPublished = FramesPublished.load(std::memory_order_relaxed),
        .missilesPublished = MissilesPublished.load(std::memory_order_relaxed),
        .clientMissilesPublished = ClientMissilesPublished.load(
            std::memory_order_relaxed),
        .serverMissilesPublished = ServerMissilesPublished.load(
            std::memory_order_relaxed),
        .writerContentionDrops = WriterContentionDrops.load(
            std::memory_order_relaxed),
        .readerContentionDrops = ReaderContentionDrops.load(
            std::memory_order_relaxed),
        .accessFaults = AccessFaults.load(std::memory_order_relaxed),
        .maximumScanMicroseconds = MaximumScanMicroseconds.load(
            std::memory_order_relaxed),
        .totalScanMicroseconds = TotalScanMicroseconds.load(
            std::memory_order_relaxed),
        .scanTimingSamples = ScanTimingSamples.load(
            std::memory_order_relaxed),
        .currentPublished = CurrentPublished.load(std::memory_order_relaxed),
        .currentClientPublished = CurrentClientPublished.load(
            std::memory_order_relaxed),
        .currentServerPublished = CurrentServerPublished.load(
            std::memory_order_relaxed),
    };
}

} // namespace RuffnecKk::MapSense
