#include "native_automap_missile.hpp"
#include "game_sites.hpp"
#include "tracked_native_transform_compat.hpp"

#include <D2RLPlugin/api.h>

#include <windows.h>

#include <RuffnecKk/seh_call.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace RuffnecKk::MapSense {
namespace {

const std::uintptr_t& ProjectClientToAutomapRva = GameSites::Rva(GameSites::Table::ProjectClientToAutomap);
const std::uintptr_t& GetUnitIdRva = GameSites::Rva(GameSites::Table::GetUnitId);
const std::uintptr_t& GetDynamicPathRva = GameSites::Rva(GameSites::Table::GetDynamicPath);
const std::uintptr_t& GetUnitClientXRva = GameSites::Rva(GameSites::Table::GetUnitClientX);
const std::uintptr_t& GetUnitClientYRva = GameSites::Rva(GameSites::Table::GetUnitClientY);
const std::uintptr_t& PathGetXRva = GameSites::Rva(GameSites::Table::PathGetX);
const std::uintptr_t& PathGetYRva = GameSites::Rva(GameSites::Table::PathGetY);
const std::uintptr_t& ClientUnitHashTableRva = GameSites::Rva(GameSites::Table::ClientUnitHashTable);
constexpr std::size_t UnitTypeOffset = 0x00;
constexpr std::size_t UnitHashNextOffset = 0x158;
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

using GetUnitIdFn = std::uint32_t(__fastcall*)(void* unit) noexcept;
using GetNativePointerFn = void*(__fastcall*)(void* value) noexcept;
using GetCoordinateFn = std::int32_t(__fastcall*)(void* value) noexcept;
using ProjectClientToAutomapFn = NativePoint*(__fastcall*)(
    void* automapContext,
    NativePoint* output,
    std::uint64_t packedClientCoordinates) noexcept;

std::uint8_t* Base{};
GetUnitIdFn GetUnitId{};
GetNativePointerFn GetDynamicPath{};
GetCoordinateFn GetUnitClientX{};
GetCoordinateFn GetUnitClientY{};
GetCoordinateFn PathGetX{};
GetCoordinateFn PathGetY{};
ProjectClientToAutomapFn ProjectClientToAutomap{};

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
std::atomic<std::uint64_t> BucketsVisited{};
std::atomic<std::uint64_t> ClientBucketsVisited{};
std::atomic<std::uint64_t> ServerBucketsVisited{};
std::atomic<std::uint64_t> TraversalLimits{};
std::atomic<std::uint64_t> CyclesRejected{};
std::atomic<std::uint64_t> UnitsObserved{};
std::atomic<std::uint64_t> ClientUnitsObserved{};
std::atomic<std::uint64_t> ServerUnitsObserved{};
std::atomic<std::uint64_t> UnitTypeRejected{};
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
static_assert(NativeClientUnitHashTypeStride == 0x400U);
static_assert(NativeServerUnitHashTableOffsetFromClient == 0x1800U);
static_assert(
    Detail::NativeClientUnitHashTableOffsetForType(NativeMissileUnitType)
    == 0xC00U);
static_assert(std::is_trivially_copyable_v<NativeAutomapMissileSnapshot>);
static_assert(std::is_standard_layout_v<NativeAutomapMissileSnapshot>);
static_assert(sizeof(NativeAutomapMissileSnapshot) == 56U);

template <typename Function>
auto At(std::uintptr_t rva) noexcept -> Function {
    // rva 0: the site was not found (game_sites.cpp); never a pointer into the image header.
    return rva == 0 ? nullptr : reinterpret_cast<Function>(Base + rva);
}

[[nodiscard]] auto IsAlignedPointer(const void* value) noexcept -> bool {
    const auto address = reinterpret_cast<std::uintptr_t>(value);
    return address >= 0x10000U
        && (address % alignof(void*)) == 0U;
}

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
    BucketsVisited.store(0U, std::memory_order_relaxed);
    ClientBucketsVisited.store(0U, std::memory_order_relaxed);
    ServerBucketsVisited.store(0U, std::memory_order_relaxed);
    TraversalLimits.store(0U, std::memory_order_relaxed);
    CyclesRejected.store(0U, std::memory_order_relaxed);
    UnitsObserved.store(0U, std::memory_order_relaxed);
    ClientUnitsObserved.store(0U, std::memory_order_relaxed);
    ServerUnitsObserved.store(0U, std::memory_order_relaxed);
    UnitTypeRejected.store(0U, std::memory_order_relaxed);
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

[[nodiscard]] auto ScanNativeMissileTable(
        std::uintptr_t tableRva,
        NativeMissileTableSource source,
        const NativeAutomapMissilePlayerPass& pass,
        MissileFrameSlot& frame,
        std::size_t& published,
        std::size_t& sourcePublished,
        std::uint64_t scanEpoch,
        std::uint64_t sequence) noexcept -> bool {
    const auto serverSource = source == NativeMissileTableSource::Server;
    auto& tableScans = serverSource ? ServerTableScans : ClientTableScans;
    auto& sourceBuckets = serverSource
        ? ServerBucketsVisited
        : ClientBucketsVisited;
    auto& sourceObserved = serverSource
        ? ServerUnitsObserved
        : ClientUnitsObserved;
    tableScans.fetch_add(1U, std::memory_order_relaxed);
    std::size_t sourceUnits{};

    auto** const buckets = reinterpret_cast<void**>(
        Base + tableRva
        + Detail::NativeClientUnitHashTableOffsetForType(
            NativeMissileUnitType));
    for (std::size_t bucketIndex = 0U;
            bucketIndex < NativeClientUnitHashBucketCount;
            ++bucketIndex) {
        BucketsVisited.fetch_add(1U, std::memory_order_relaxed);
        sourceBuckets.fetch_add(1U, std::memory_order_relaxed);
        void* unit = buckets[bucketIndex];
        void* fast = unit;
        std::size_t bucketUnits{};

        while (unit != nullptr) {
            if (!IsAlignedPointer(unit)) {
                AccessFaults.fetch_add(1U, std::memory_order_relaxed);
                return false;
            }
            if (!Detail::MayVisitNativeMissileUnit(
                    sourceUnits,
                    bucketUnits)) {
                TraversalLimits.fetch_add(1U, std::memory_order_relaxed);
                return false;
            }

            auto* const unitBytes = static_cast<std::uint8_t*>(unit);
            void* const next = *reinterpret_cast<void**>(
                unitBytes + UnitHashNextOffset);
            if (next != nullptr && !IsAlignedPointer(next)) {
                AccessFaults.fetch_add(1U, std::memory_order_relaxed);
                return false;
            }
            ++sourceUnits;
            ++bucketUnits;
            UnitsObserved.fetch_add(1U, std::memory_order_relaxed);
            sourceObserved.fetch_add(1U, std::memory_order_relaxed);

            // Floyd's algorithm detects every finite hash-chain cycle
            // without allocating or retaining native pointers.
            void* const slow = next;
            if (fast != nullptr) {
                if (!IsAlignedPointer(fast)) {
                    AccessFaults.fetch_add(1U, std::memory_order_relaxed);
                    return false;
                }
                fast = *reinterpret_cast<void**>(
                    static_cast<std::uint8_t*>(fast) + UnitHashNextOffset);
                if (fast != nullptr) {
                    if (!IsAlignedPointer(fast)) {
                        AccessFaults.fetch_add(1U, std::memory_order_relaxed);
                        return false;
                    }
                    fast = *reinterpret_cast<void**>(
                        static_cast<std::uint8_t*>(fast)
                            + UnitHashNextOffset);
                }
            }
            if (slow != nullptr && slow == fast) {
                CyclesRejected.fetch_add(1U, std::memory_order_relaxed);
                return false;
            }

            const auto unitType = *reinterpret_cast<const std::uint32_t*>(
                unitBytes + UnitTypeOffset);
            if (unitType != NativeMissileUnitType) {
                UnitTypeRejected.fetch_add(1U, std::memory_order_relaxed);
                return false;
            }

            const auto unitId = GetUnitId(unit);
            const auto classId = ReadNativeUnitClassId(unit);
            if (unitId == UINT32_MAX) {
                InvalidUnitIds.fetch_add(1U, std::memory_order_relaxed);
            } else if (classId < 0) {
                InvalidClassIds.fetch_add(1U, std::memory_order_relaxed);
            } else {
                const auto existing = frame.identities.Find(unitId, classId);
                if (existing == Detail::NativeMissileIdentityResult::DuplicateClient
                    || existing
                        == Detail::NativeMissileIdentityResult::DuplicateServer) {
                    CountDuplicateIdentity(source, existing);
                    unit = next;
                    continue;
                }
                if (existing
                        == Detail::NativeMissileIdentityResult::ClassConflict) {
                    ClassConflictsRejected.fetch_add(
                        1U,
                        std::memory_order_relaxed);
                    unit = next;
                    continue;
                }
                if (existing != Detail::NativeMissileIdentityResult::Missing) {
                    TraversalLimits.fetch_add(1U, std::memory_order_relaxed);
                    return false;
                }

                void* const path = GetDynamicPath(unit);
                if (!IsAlignedPointer(path)) {
                    PathRejected.fetch_add(1U, std::memory_order_relaxed);
                } else {
                    const auto worldX = PathGetX(path);
                    const auto worldY = PathGetY(path);
                    constexpr auto MaximumPathCoordinate =
                        static_cast<std::int32_t>(
                            (std::numeric_limits<std::uint16_t>::max)());
                    if (worldX < 0 || worldX > MaximumPathCoordinate
                        || worldY < 0 || worldY > MaximumPathCoordinate) {
                        PathRejected.fetch_add(1U, std::memory_order_relaxed);
                    } else {
                        const auto clientX = GetUnitClientX(unit);
                        const auto clientY = GetUnitClientY(unit);
                        const auto packedClientCoordinates =
                            static_cast<std::uint64_t>(
                                static_cast<std::uint32_t>(clientX))
                            | (static_cast<std::uint64_t>(
                                static_cast<std::uint32_t>(clientY))
                                << 32U);
                        NativePoint projected{};
                        if (ProjectClientToAutomap(
                                pass.automapContext,
                                &projected,
                                packedClientCoordinates) != &projected) {
                            ProjectionRejected.fetch_add(
                                1U,
                                std::memory_order_relaxed);
                        } else if (projected.x < pass.clipLeft
                            || projected.y < pass.clipTop
                            || static_cast<std::int64_t>(projected.x)
                                >= static_cast<std::int64_t>(pass.clipLeft)
                                    + pass.clipWidth
                            || static_cast<std::int64_t>(projected.y)
                                >= static_cast<std::int64_t>(pass.clipTop)
                                    + pass.clipHeight) {
                            NativeClipRejected.fetch_add(
                                1U,
                                std::memory_order_relaxed);
                        } else if (published >= frame.snapshots.size()) {
                            TraversalLimits.fetch_add(
                                1U,
                                std::memory_order_relaxed);
                            return false;
                        } else {
                            const auto inserted = frame.identities.Insert(
                                unitId,
                                classId,
                                serverSource);
                            if (inserted
                                    != Detail::NativeMissileIdentityResult::Inserted) {
                                if (inserted
                                        == Detail::NativeMissileIdentityResult::DuplicateClient
                                    || inserted
                                        == Detail::NativeMissileIdentityResult::DuplicateServer) {
                                    CountDuplicateIdentity(source, inserted);
                                    unit = next;
                                    continue;
                                }
                                if (inserted
                                        == Detail::NativeMissileIdentityResult::ClassConflict) {
                                    ClassConflictsRejected.fetch_add(
                                        1U,
                                        std::memory_order_relaxed);
                                    unit = next;
                                    continue;
                                }
                                TraversalLimits.fetch_add(
                                    1U,
                                    std::memory_order_relaxed);
                                return false;
                            }
                            frame.snapshots[published++] = {
                                .unitId = unitId,
                                .classId = classId,
                                .x = projected.x,
                                .y = projected.y,
                                .worldSubtileX =
                                    static_cast<std::uint16_t>(worldX),
                                .worldSubtileY =
                                    static_cast<std::uint16_t>(worldY),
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
                    }
                }
            }
            unit = next;
        }
    }
    return true;
}

[[nodiscard]] auto ValidateRuntime(
        const D2RL::PluginContext* context) noexcept -> bool {
    constexpr std::array<std::uint8_t, 41> clientUnitHashLookupExpected{
        0x48, 0x63, 0xC2, 0x48, 0x8B, 0x04, 0xC1, 0x48,
        0x85, 0xC0, 0x74, 0x1A, 0x44, 0x39, 0x40, 0x08,
        0x75, 0x05, 0x44, 0x39, 0x08, 0x74, 0x11, 0x48,
        0x8B, 0x88, 0x58, 0x01, 0x00, 0x00, 0x48, 0x8B,
        0xC1, 0x48, 0x85, 0xC9, 0xEB, 0xE4, 0x33, 0xC0,
        0xC3};
    // Every game site the missile markers use (game_patterns.h, feature "missiles"), found by
    // its own bytes at load (game_sites.cpp).
    return GameSites::Ready(GameSites::Table::Feature_missiles)
        && Detail::ValidateClientUnitHashLookup(
            context, clientUnitHashLookupExpected, true);
}

} // namespace

auto IsNativeAutomapMissileCollectorActive() noexcept -> bool {
    return Active.load(std::memory_order_acquire);
}

auto InitializeNativeAutomapMissile(
        const D2RL::PluginContext* context) noexcept -> bool {
    if (!D2RL::HasContext(context)
        || context->apiVersion != D2RL_PLUGIN_API_VERSION
        || context->exeBase == 0U) {
        return false;
    }
    if (Active.load(std::memory_order_acquire)) return true;
    if (!ValidateRuntime(context)) {
        context->LogWarn(
            "MapSense: native client/server missile-table signature or ABI mismatch; missile collection refused.");
        return false;
    }

    Base = reinterpret_cast<std::uint8_t*>(context->exeBase);
    GetUnitId = At<GetUnitIdFn>(GetUnitIdRva);
    GetDynamicPath = At<GetNativePointerFn>(GetDynamicPathRva);
    GetUnitClientX = At<GetCoordinateFn>(GetUnitClientXRva);
    GetUnitClientY = At<GetCoordinateFn>(GetUnitClientYRva);
    PathGetX = At<GetCoordinateFn>(PathGetXRva);
    PathGetY = At<GetCoordinateFn>(PathGetYRva);
    ProjectClientToAutomap = At<ProjectClientToAutomapFn>(
        ProjectClientToAutomapRva);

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
    Active.store(true, std::memory_order_release);
    return true;
}

void ShutdownNativeAutomapMissile() noexcept {
    CollectionEnabled.store(false, std::memory_order_release);
    Active.store(false, std::memory_order_release);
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
        || Base == nullptr || pass.automapContext == nullptr
        || pass.nativeWidth <= 0 || pass.nativeHeight <= 0
        || pass.clipWidth <= 0 || pass.clipHeight <= 0
        || pass.observedTick == 0U) {
        return;
    }

    AutomapPulses.fetch_add(1U, std::memory_order_relaxed);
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
            complete = ScanNativeMissileTable(
                ClientUnitHashTableRva,
                NativeMissileTableSource::Client,
                pass,
                frame,
                published,
                clientPublished,
                scanEpoch,
                sequence);
            if (complete) {
                // The server table sits 0x1800 bytes after the client one (0x2A25110 in the
                // reference image); the client table is found by its bytes.
                complete = ScanNativeMissileTable(
                    ClientUnitHashTableRva + NativeServerUnitHashTableOffsetFromClient,
                    NativeMissileTableSource::Server,
                    pass,
                    frame,
                    published,
                    serverPublished,
                    scanEpoch,
                    sequence);
            }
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
        .bucketsVisited = BucketsVisited.load(std::memory_order_relaxed),
        .clientBucketsVisited = ClientBucketsVisited.load(
            std::memory_order_relaxed),
        .serverBucketsVisited = ServerBucketsVisited.load(
            std::memory_order_relaxed),
        .traversalLimits = TraversalLimits.load(std::memory_order_relaxed),
        .cyclesRejected = CyclesRejected.load(std::memory_order_relaxed),
        .unitsObserved = UnitsObserved.load(std::memory_order_relaxed),
        .clientUnitsObserved = ClientUnitsObserved.load(
            std::memory_order_relaxed),
        .serverUnitsObserved = ServerUnitsObserved.load(
            std::memory_order_relaxed),
        .unitTypeRejected = UnitTypeRejected.load(std::memory_order_relaxed),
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
