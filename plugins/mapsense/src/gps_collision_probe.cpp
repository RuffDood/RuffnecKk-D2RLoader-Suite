#include "gps_collision_probe.hpp"
#include "game_sites.hpp"

#include <D2RLPlugin/api.h>

#include <windows.h>

#include <RuffnecKk/seh_call.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>

namespace RuffnecKk::MapSense {
namespace {


#ifndef RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
#define RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE 0
#endif

using NativeGridFn = void(__fastcall*)(void*) noexcept;

// alignas(16) is required for the native room; the resulting tail padding is harmless. MSVC
// reports that padding (C4324) only in Debug, where std::vector is 32 bytes, which broke the
// /WX Debug build.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct alignas(16) PrivateActiveRoomClone final {
    std::array<std::byte, GpsCollisionProbeCloneBytes> descriptor{};
    std::vector<void*> neighbours;
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

static_assert(offsetof(PrivateActiveRoomClone, descriptor) == 0U);
static_assert(GpsCollisionProbeCloneBytes
    >= GpsCollisionProbeCoordinatesOffset + 0x20U);
static_assert(GpsCollisionProbeGridOffset + sizeof(void*)
    <= GpsCollisionProbeCloneBytes);
static_assert(GpsCollisionProbeNeighbourCountOffset + sizeof(std::uint32_t)
    <= GpsCollisionProbeCloneBytes);

std::atomic_bool Active{};
std::atomic<NativeGridFn> AllocateGrid{};
std::atomic<NativeGridFn> FreeGrid{};

// Keep structured exception handling in leaf functions. This keeps native
// access faults from crossing C++ objects that require stack unwinding.
[[nodiscard]] auto CopyNativeMemory(
        void* destination, const void* source, std::size_t size) noexcept -> bool {
    return RuffnecKk::SehCall([&] {
        std::memcpy(destination, source, size);
    });
}

[[nodiscard]] auto InvokeNativeGrid(
        GpsCollisionProbeGridFn function, void* room) noexcept -> bool {
    return RuffnecKk::SehCall([&] {
        function(room);
    });
}

struct NativeCollisionGridView final {
    std::array<std::int32_t, 4U> dimensions{};
    void* cells{};
};

[[nodiscard]] auto ReadNativeCollisionGrid(
        const void* grid, NativeCollisionGridView& output) noexcept -> bool {
    return grid != nullptr
        && CopyNativeMemory(output.dimensions.data(), grid, output.dimensions.size()
            * sizeof(output.dimensions.front()))
        && CopyNativeMemory(&output.cells,
            static_cast<const std::byte*>(grid) + GpsCollisionProbeGridCellsOffset,
            sizeof(output.cells));
}

template <typename T>
[[nodiscard]] auto ReadField(
        const std::array<std::byte, GpsCollisionProbeCloneBytes>& bytes,
        std::size_t offset,
        T& output) noexcept -> bool {
    static_assert(std::is_trivially_copyable_v<T>);
    if (offset > bytes.size() || bytes.size() - offset < sizeof(T)) return false;
    std::memcpy(&output, bytes.data() + offset, sizeof(T));
    return true;
}

template <typename T>
auto WriteField(
        std::array<std::byte, GpsCollisionProbeCloneBytes>& bytes,
        std::size_t offset,
        const T& value) noexcept -> bool {
    static_assert(std::is_trivially_copyable_v<T>);
    if (offset > bytes.size() || bytes.size() - offset < sizeof(T)) return false;
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
    return true;
}

[[nodiscard]] auto IsElapsed(
        std::chrono::steady_clock::time_point started,
        const GpsCollisionProbeLimits& limits) noexcept -> bool {
    return limits.maximumDuration.count() <= 0
        || std::chrono::steady_clock::now() - started > limits.maximumDuration;
}

[[nodiscard]] auto ReadLiveClone(
        void* liveRoom,
        std::span<void* const> activeRooms,
        const GpsCollisionProbeLimits& limits,
        const GpsCollisionProbeCallbacks& callbacks,
        const GpsCollisionProbeIdentity& expected,
        PrivateActiveRoomClone& clone,
        std::vector<std::uint32_t>& relationIndices,
        std::uint64_t& rawNeighbourEntries,
        std::uint32_t& relationStart,
        std::uint32_t& relationCount) noexcept -> GpsCollisionProbeStatus {
    if (liveRoom == nullptr) return GpsCollisionProbeStatus::MissingRoom;
    if (!CopyNativeMemory(clone.descriptor.data(), liveRoom,
            clone.descriptor.size())) {
        return GpsCollisionProbeStatus::NativeFailure;
    }

    void* liveNeighbours{};
    std::uint32_t neighbourCount{};
    if (!ReadField(clone.descriptor, GpsCollisionProbeNeighboursOffset,
            liveNeighbours)
        || !ReadField(clone.descriptor, GpsCollisionProbeNeighbourCountOffset,
            neighbourCount)
        || (neighbourCount != 0U && liveNeighbours == nullptr)) {
        return GpsCollisionProbeStatus::MissingRoom;
    }
    if (neighbourCount > limits.maximumRawNeighbours
        || rawNeighbourEntries > limits.maximumRawNeighbours - neighbourCount) {
        return GpsCollisionProbeStatus::BudgetExceeded;
    }
    rawNeighbourEntries += neighbourCount;

    try {
        clone.neighbours.resize(neighbourCount);
    } catch (...) {
        return GpsCollisionProbeStatus::NativeFailure;
    }
    if (neighbourCount != 0U) {
        if (!CopyNativeMemory(clone.neighbours.data(), liveNeighbours,
                static_cast<std::size_t>(neighbourCount) * sizeof(void*))) {
            return GpsCollisionProbeStatus::NativeFailure;
        }
    }
    const auto cloneAddress = static_cast<void*>(clone.descriptor.data());
    relationStart = static_cast<std::uint32_t>(relationIndices.size());
    relationCount = 0U;
    try {
        std::uint32_t selfCount{};
        for (std::size_t index = 0U; index < clone.neighbours.size(); ++index) {
            auto& neighbour = clone.neighbours[index];
            const auto liveNeighbour = neighbour;
            if (liveNeighbour == nullptr) {
                return GpsCollisionProbeStatus::MissingRoom;
            }
            if (std::find(clone.neighbours.begin(),
                    clone.neighbours.begin() + static_cast<std::ptrdiff_t>(index),
                    liveNeighbour) != clone.neighbours.begin()
                        + static_cast<std::ptrdiff_t>(index)) {
                return GpsCollisionProbeStatus::InvalidInput;
            }
            const auto found = std::find(activeRooms.begin(), activeRooms.end(),
                liveNeighbour);
            if (found == activeRooms.end()) {
                if (callbacks.validateForeignNeighbour == nullptr
                    || !callbacks.validateForeignNeighbour(
                        callbacks.userData, liveNeighbour, expected)) {
                    return GpsCollisionProbeStatus::MissingRoom;
                }
                // The native allocator needs boundary rooms to reconstruct its
                // private CollMap. MSNC v1 cannot represent cross-level links.
                continue;
            }
            const auto relationIndex = static_cast<std::uint32_t>(
                std::distance(activeRooms.begin(), found));
            if (relationIndices.size() >= limits.maximumRelations) {
                return GpsCollisionProbeStatus::BudgetExceeded;
            }
            relationIndices.push_back(relationIndex);
            ++relationCount;
            if (neighbour == liveRoom) {
                neighbour = cloneAddress;
                ++selfCount;
            }
        }
        if (selfCount != 1U) return GpsCollisionProbeStatus::InvalidInput;
    } catch (...) {
        return GpsCollisionProbeStatus::NativeFailure;
    }
    void* clonedNeighbours = clone.neighbours.empty()
        ? nullptr : static_cast<void*>(clone.neighbours.data());
    if (!WriteField(clone.descriptor, GpsCollisionProbeNeighboursOffset,
            clonedNeighbours)
        || !WriteField(clone.descriptor, GpsCollisionProbeNeighbourCountOffset,
            neighbourCount)) {
        return GpsCollisionProbeStatus::NativeFailure;
    }
    return GpsCollisionProbeStatus::Complete;
}

[[nodiscard]] auto CopyCloneGrid(
        const PrivateActiveRoomClone& clone,
        const GpsCollisionProbeLimits& limits,
        std::uint64_t& cellsTotal,
        GpsCollisionProbeRoom& output) noexcept -> GpsCollisionProbeStatus {
    void* grid{};
    if (!ReadField(clone.descriptor, GpsCollisionProbeGridOffset, grid)
        || grid == nullptr) {
        return GpsCollisionProbeStatus::NativeFailure;
    }
    NativeCollisionGridView nativeGrid;
    if (!ReadNativeCollisionGrid(grid, nativeGrid)
        || nativeGrid.dimensions[0] < 0 || nativeGrid.dimensions[1] < 0
        || nativeGrid.dimensions[2] <= 0 || nativeGrid.dimensions[3] <= 0) {
        return GpsCollisionProbeStatus::NativeFailure;
    }
    const auto width = static_cast<std::uint64_t>(nativeGrid.dimensions[2]);
    const auto height = static_cast<std::uint64_t>(nativeGrid.dimensions[3]);
    if (width > limits.maximumCells || height > limits.maximumCells
        || width > limits.maximumCells / height) {
        return GpsCollisionProbeStatus::BudgetExceeded;
    }
    const auto count = width * height;
    if (cellsTotal > limits.maximumCells - count) {
        return GpsCollisionProbeStatus::BudgetExceeded;
    }
    if (nativeGrid.cells == nullptr) return GpsCollisionProbeStatus::NativeFailure;

    try {
        output.subtileX = nativeGrid.dimensions[0];
        output.subtileY = nativeGrid.dimensions[1];
        output.width = nativeGrid.dimensions[2];
        output.height = nativeGrid.dimensions[3];
        output.cells.resize(static_cast<std::size_t>(count));
        if (!CopyNativeMemory(output.cells.data(), nativeGrid.cells,
                static_cast<std::size_t>(count) * sizeof(std::uint16_t))) {
            output = {};
            return GpsCollisionProbeStatus::NativeFailure;
        }
    } catch (...) {
        output = {};
        return GpsCollisionProbeStatus::NativeFailure;
    }
    cellsTotal += count;
    return GpsCollisionProbeStatus::Complete;
}

[[nodiscard]] auto PreflightCloneGridBudget(
        const PrivateActiveRoomClone& clone,
        const GpsCollisionProbeLimits& limits,
        std::uint64_t& plannedCells) noexcept -> GpsCollisionProbeStatus {
    std::int32_t width{};
    std::int32_t height{};
    if (!ReadField(clone.descriptor,
            GpsCollisionProbeCoordinatesOffset + 0x08U, width)
        || !ReadField(clone.descriptor,
            GpsCollisionProbeCoordinatesOffset + 0x0CU, height)
        || width <= 0 || height <= 0) {
        return GpsCollisionProbeStatus::NativeFailure;
    }
    const auto width64 = static_cast<std::uint64_t>(width);
    const auto height64 = static_cast<std::uint64_t>(height);
    if (width64 > limits.maximumCells
        || height64 > limits.maximumCells
        || width64 > limits.maximumCells / height64) {
        return GpsCollisionProbeStatus::BudgetExceeded;
    }
    const auto count = width64 * height64;
    if (plannedCells > limits.maximumCells - count) {
        return GpsCollisionProbeStatus::BudgetExceeded;
    }
    plannedCells += count;
    return GpsCollisionProbeStatus::Complete;
}

} // namespace

auto RunGpsCollisionProbeWithCallbacks(
        std::span<void* const> activeRooms,
        const GpsCollisionProbeLimits& limits,
        const GpsCollisionProbeCallbacks& callbacks,
        GpsCollisionProbeResult& output) noexcept -> bool {
    output = {};
    if (callbacks.readIdentity == nullptr || callbacks.allocateGrid == nullptr
        || callbacks.freeGrid == nullptr || activeRooms.empty()
        || activeRooms.size() > limits.maximumRooms
        || limits.maximumRooms == 0U || limits.maximumRelations == 0U
        || limits.maximumRawNeighbours == 0U
        || limits.maximumCells == 0U || limits.maximumDuration.count() <= 0) {
        output.status = GpsCollisionProbeStatus::InvalidInput;
        return false;
    }
    for (std::size_t index = 0U; index < activeRooms.size(); ++index) {
        if (activeRooms[index] == nullptr) {
            output.status = GpsCollisionProbeStatus::MissingRoom;
            return false;
        }
        if (std::find(activeRooms.begin(), activeRooms.begin() + index,
                activeRooms[index]) != activeRooms.begin() + index) {
            output.status = GpsCollisionProbeStatus::InvalidInput;
            return false;
        }
    }

    const auto started = std::chrono::steady_clock::now();
    GpsCollisionProbeIdentity expected{};
    if (!callbacks.readIdentity(callbacks.userData, expected)) {
        output.status = GpsCollisionProbeStatus::SessionDrift;
        return false;
    }

    GpsCollisionProbeArtifact artifact;
    artifact.identity = expected;
    try {
        artifact.rooms.reserve(activeRooms.size());
    } catch (...) {
        output.status = GpsCollisionProbeStatus::NativeFailure;
        return false;
    }

    std::uint64_t cells{};
    std::uint64_t plannedCells{};
    std::uint64_t rawNeighbourEntries{};
    for (void* const liveRoom : activeRooms) {
        if (IsElapsed(started, limits)) {
            output.status = GpsCollisionProbeStatus::BudgetExceeded;
            return false;
        }
        GpsCollisionProbeIdentity before{};
        if (!callbacks.readIdentity(callbacks.userData, before) || before != expected) {
            output.status = GpsCollisionProbeStatus::SessionDrift;
            return false;
        }

        PrivateActiveRoomClone clone;
        GpsCollisionProbeRoom room;
        const auto cloneState = ReadLiveClone(liveRoom, activeRooms, limits,
            callbacks, expected, clone, artifact.relations, rawNeighbourEntries,
            room.relationStart, room.relationCount);
        if (cloneState != GpsCollisionProbeStatus::Complete) {
            output.status = cloneState;
            return false;
        }

        const auto preflightState = PreflightCloneGridBudget(
            clone, limits, plannedCells);
        if (preflightState != GpsCollisionProbeStatus::Complete) {
            output.status = preflightState;
            return false;
        }

        void* nullGrid{};
        if (!WriteField(clone.descriptor, GpsCollisionProbeGridOffset, nullGrid)) {
            output.status = GpsCollisionProbeStatus::NativeFailure;
            return false;
        }
        auto* const cloneRoom = static_cast<void*>(clone.descriptor.data());
        if (!InvokeNativeGrid(callbacks.allocateGrid, cloneRoom)) {
            void* partialGrid{};
            if (ReadField(clone.descriptor, GpsCollisionProbeGridOffset, partialGrid)
                && partialGrid != nullptr) {
                (void)InvokeNativeGrid(callbacks.freeGrid, cloneRoom);
            }
            output.status = GpsCollisionProbeStatus::NativeFailure;
            return false;
        }
        void* grid{};
        (void)ReadField(clone.descriptor, GpsCollisionProbeGridOffset, grid);
        const auto copyState = grid != nullptr
            ? CopyCloneGrid(clone, limits, cells, room)
            : GpsCollisionProbeStatus::NativeFailure;
        const auto freed = InvokeNativeGrid(callbacks.freeGrid, cloneRoom);
        if (!freed) {
            output.status = GpsCollisionProbeStatus::NativeFailure;
            return false;
        }
        if (copyState != GpsCollisionProbeStatus::Complete) {
            output.status = copyState;
            return false;
        }
        room.levelId = expected.levelId;

        GpsCollisionProbeIdentity after{};
        if (!callbacks.readIdentity(callbacks.userData, after) || after != expected) {
            output.status = GpsCollisionProbeStatus::SessionDrift;
            return false;
        }
        try {
            artifact.rooms.push_back(std::move(room));
        } catch (...) {
            output.status = GpsCollisionProbeStatus::NativeFailure;
            return false;
        }
    }
    if (IsElapsed(started, limits)) {
        output.status = GpsCollisionProbeStatus::BudgetExceeded;
        return false;
    }
    GpsCollisionProbeIdentity finalIdentity{};
    if (!callbacks.readIdentity(callbacks.userData, finalIdentity)
        || finalIdentity != expected) {
        output.status = GpsCollisionProbeStatus::SessionDrift;
        return false;
    }
    artifact.allRoomsActive = true;
    artifact.shadowCollisionsRebuilt = true;
    artifact.sessionStable = true;
    output.status = GpsCollisionProbeStatus::Complete;
    output.artifact = std::move(artifact);
    return true;
}

auto InitializeGpsCollisionProbe(const D2RL::PluginContext* context) noexcept -> bool {
#if !RUFFNECKK_MAPSENSE_ENABLE_GPS_COLLISION_PROBE
    (void)context;
    return true;
#else
    ShutdownGpsCollisionProbe();
    if (!D2RL::HasContext(context) || context->exeBase == 0U) return false;
    if (!GameSites::Ready(GameSites::Table::Feature_collision_probe)) {
        context->LogError("MapSense: GPS collision probe game code not found; diagnostic disabled.");
        return false;
    }
    AllocateGrid.store(reinterpret_cast<NativeGridFn>(
        context->exeBase + CollisionAllocateGridRva), std::memory_order_release);
    FreeGrid.store(reinterpret_cast<NativeGridFn>(
        context->exeBase + CollisionFreeGridRva), std::memory_order_release);
    Active.store(true, std::memory_order_release);
    return true;
#endif
}

void ShutdownGpsCollisionProbe() noexcept {
    Active.store(false, std::memory_order_release);
    AllocateGrid.store(nullptr, std::memory_order_release);
    FreeGrid.store(nullptr, std::memory_order_release);
}

void ResetGpsCollisionProbe() noexcept {
    // The probe retains only process-lifetime native function pointers.
    // Per-session capture state is owned by RevealEngine.
}

auto IsGpsCollisionProbeActive() noexcept -> bool {
    return Active.load(std::memory_order_acquire)
        && AllocateGrid.load(std::memory_order_acquire) != nullptr
        && FreeGrid.load(std::memory_order_acquire) != nullptr;
}

auto RunGpsCollisionProbe(
        std::span<void* const> activeRooms,
        const GpsCollisionProbeLimits& limits,
        GpsCollisionProbeReadIdentityFn readIdentity,
        GpsCollisionProbeValidateForeignNeighbourFn validateForeignNeighbour,
        void* userData,
        GpsCollisionProbeResult& output) noexcept -> bool {
    if (!IsGpsCollisionProbeActive()) {
        output = {.status = GpsCollisionProbeStatus::Inactive};
        return false;
    }
    const auto allocateGrid = AllocateGrid.load(std::memory_order_acquire);
    const auto freeGrid = FreeGrid.load(std::memory_order_acquire);
    if (allocateGrid == nullptr || freeGrid == nullptr) {
        output = {.status = GpsCollisionProbeStatus::Inactive};
        return false;
    }
    return RunGpsCollisionProbeWithCallbacks(activeRooms, limits, {
        .readIdentity = readIdentity,
        .validateForeignNeighbour = validateForeignNeighbour,
        .allocateGrid = allocateGrid,
        .freeGrid = freeGrid,
        .userData = userData,
    }, output);
}

} // namespace RuffnecKk::MapSense
