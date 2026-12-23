#include "automap_hook_bridge.hpp"
#include "pyre_automap_witness.hpp"
#include "pyre_r5_automap_witness.hpp"
#include "pyre_r6_automap_witness.hpp"
#include "pyre_r27_automap_witness.hpp"
#include "celestial_automap_witness.hpp"
#include "celestial_182_automap_witness.hpp"
#include "pd2r_loot_filter_automap_witness.hpp"
#include <atomic>

#include <algorithm>
#include <cstring>
#include <limits>

namespace RuffnecKk::MapSense::Detail {
namespace {

struct AutomapHookProfile {
    AutomapOwner owner;
    std::uintptr_t callbackRva;
    std::uintptr_t slotRva;
    std::span<const std::uint8_t> witness;
};

constexpr std::array AutomapHookProfiles{
    AutomapHookProfile{AutomapOwner::Pyre, PyreAutomapCallbackRva, PyreAutomapOriginalSlotRva,
        PyreCallbackWitness},
    AutomapHookProfile{AutomapOwner::Pyre, 0x84C0, 0x19F900, PyreR5CallbackWitness},
    AutomapHookProfile{AutomapOwner::Pyre, 0x1AF90, 0x170240, PyreR6CallbackWitness},
    AutomapHookProfile{AutomapOwner::Pyre, PyreR27CallbackRva, PyreR27OriginalSlotRva,
        PyreR27CallbackWitness},
    AutomapHookProfile{AutomapOwner::Celestial, CelestialAutomapCallbackRva,
        CelestialAutomapOriginalSlotRva, CelestialCallbackWitness},
    AutomapHookProfile{AutomapOwner::Celestial, Celestial182AutomapCallbackRva,
        Celestial182AutomapOriginalSlotRva, Celestial182CallbackWitness},
};

// Relays between the entry jump and the callback: one up to D2RLoader 1.4.1, two on 1.4.2
// (beside the game image, then in the loader's hook table).
constexpr int MaxRelayJumps = 2;

AutomapHookRoute Attached{};
void* AttachedCallback{};
std::atomic<ReturningAutomapPass> ReturningOriginal{};
std::atomic<AutomapPass> ReturningObserver{};

std::uint64_t __fastcall ReturningBridge(void* unit, void* context) noexcept {
    const auto original = ReturningOriginal.load(std::memory_order_acquire);
    if (original == nullptr) return 0;
    const auto result = original(unit, context);
    const auto observer = ReturningObserver.load(std::memory_order_acquire);
    if (observer != nullptr) observer(unit, context);
    return result;
}

auto Read(std::uintptr_t address, void* destination, std::size_t size) noexcept -> bool {
    SIZE_T read{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address),
        destination, size, &read) != FALSE && read == size;
}

auto Region(std::uintptr_t address, std::size_t size, bool executable,
        bool writable = false) noexcept -> bool {
    MEMORY_BASIC_INFORMATION info{};
    if (size == 0 || address > UINTPTR_MAX - size
        || VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) != sizeof(info)
        || info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0
        || address + size > reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize)
        return false;
    const auto protect = info.Protect & 0xFFU;
    const bool isExecutable = protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ
        || protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
    const bool isWritable = protect == PAGE_READWRITE || protect == PAGE_WRITECOPY
        || protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
    return (!executable || isExecutable) && (!writable || isWritable);
}

auto Matches(std::uintptr_t address, std::span<const std::uint8_t> expected) noexcept -> bool {
    std::array<std::uint8_t, 1024> bytes{};
    return expected.size() <= bytes.size() && Read(address, bytes.data(), expected.size())
        && std::equal(expected.begin(), expected.end(), bytes.begin());
}

// Accept only the two ordinary x64 jump encodings used by the witnessed hook
// path. Callers bound the chain (MaxRelayJumps); arbitrary executable pointers are insufficient.
auto JumpDestination(std::uintptr_t address, std::uintptr_t& destination) noexcept -> bool {
    std::array<std::uint8_t, 6> bytes{};
    if (!Region(address, bytes.size(), true) || !Read(address, bytes.data(), bytes.size()))
        return false;
    if (bytes[0] == 0xE9) {
        std::int32_t relative{};
        std::memcpy(&relative, bytes.data() + 1, sizeof(relative));
        destination = address + 5U + static_cast<std::uintptr_t>(relative);
        return Region(destination, 1, true);
    }
    if (bytes[0] == 0xFF && bytes[1] == 0x25) {
        std::int32_t relative{};
        std::memcpy(&relative, bytes.data() + 2, sizeof(relative));
        return Read(address + 6U + static_cast<std::uintptr_t>(relative),
            &destination, sizeof(destination)) && Region(destination, 1, true);
    }
    return false;
}

// All boundaries precede the first relative CALL. Reconstructing this prefix
// plus an exact jump back proves the original slot reaches the native function,
// rather than a third callback that would create an unknown chain or recursion.
auto NativeTrampoline(std::uintptr_t trampoline, std::uintptr_t entry,
        std::span<const std::uint8_t> expected) noexcept -> bool {
    constexpr std::array<std::size_t, 7> boundaries{5, 6, 10, 13, 18, 23, 26};
    for (const auto size : boundaries) {
        std::uintptr_t resume{};
        if (size >= expected.size() || !Region(trampoline, size, true)
            || !Matches(trampoline, expected.first(size))
            || !JumpDestination(trampoline + size, resume) || resume != entry + size)
            continue;
        return Matches(entry + size, expected.subspan(size));
    }
    return false;
}

auto InModuleImage(std::uintptr_t address, HMODULE module) noexcept -> bool {
    MEMORY_BASIC_INFORMATION info{};
    return VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) == sizeof(info)
        && info.AllocationBase == module;
}

auto RipTarget(std::uintptr_t callback, std::size_t displacementOffset, std::size_t instructionEnd,
        std::uintptr_t& target) noexcept -> bool {
    std::int32_t displacement{};
    if (!Read(callback + displacementOffset, &displacement, sizeof(displacement))) return false;
    target = callback + instructionEnd + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(displacement));
    return true;
}

// PD2R's loot filter has no fixed callback RVA: it is rebuilt often. Its callback is admitted
// by instruction skeleton, inside the owner's own image, and its original-call slot is the one
// the callback itself loads before calling it through the module's CFG dispatch pointer.
auto Pd2rLootFilterSlot(std::uintptr_t callback, HMODULE module, std::uintptr_t& slot) noexcept -> bool {
    constexpr auto& skeleton = Pd2rLootFilterCallbackSkeleton;
    std::array<std::uint8_t, skeleton.size()> bytes{};
    if (!InModuleImage(callback, module) || !Region(callback, bytes.size(), true)
        || !Read(callback, bytes.data(), bytes.size())) return false;
    for (std::size_t index = 0; index < skeleton.size(); ++index) {
        if (skeleton[index] <= 0xFFU && skeleton[index] != bytes[index]) return false;
    }
    std::uintptr_t dispatch{};
    return RipTarget(callback, Pd2rLootFilterSlotDisplacementOffset, Pd2rLootFilterSlotLoadEnd, slot)
        && RipTarget(callback, Pd2rLootFilterDispatchDisplacementOffset,
            Pd2rLootFilterDispatchCallEnd, dispatch)
        && InModuleImage(dispatch, module) && Region(dispatch, sizeof(void*), false);
}

} // namespace

auto ExchangeAutomapSlot(void** slot, void* expected, void* replacement) noexcept -> bool {
    return slot != nullptr && reinterpret_cast<std::uintptr_t>(slot) % alignof(void*) == 0
        && Region(reinterpret_cast<std::uintptr_t>(slot), sizeof(void*), false, true)
        && InterlockedCompareExchangePointer(slot, replacement, expected) == expected;
}

auto QualifyAutomapHookRoute(const D2RL::PluginContext* context,
        std::span<const std::uint8_t> expected, AutomapHookRoute& route) noexcept -> bool {
    const auto reject = [context](const char* message) noexcept {
        if (context != nullptr) context->LogWarn(message);
        return false;
    };
    route = {};
    if (context == nullptr || context->exeBase == 0 || expected.size() != 32U) return reject("MapSense ESRDIAG1: automap-route stage=invalid-context-or-witness-size.");
    const auto entry = context->exeBase + AutomapEntryRva;
    if (!Region(entry, expected.size(), true)) return reject("MapSense ESRDIAG1: automap-route stage=entry-not-executable.");
    if (Matches(entry, expected)) return true;
    const D2RL::DiagnosticsService* diagnostics{};
    if (context->QueryService(&diagnostics) != D2RL::ServiceQueryResult::Success
        || !D2RL::HasDiagnosticsServiceField(diagnostics, D2RL::DiagnosticsServiceRequiredSize)
        || diagnostics->queryHookStatus == nullptr) return reject("MapSense ESRDIAG1: automap-route stage=diagnostics-service-unavailable.");
    D2RL::Diagnostics::HookQuery query{
        .structSize = D2RL::Diagnostics::HookQuerySize, .rva = AutomapEntryRva,
        .expected = expected.data(), .expectedSize = static_cast<std::uint32_t>(expected.size())};
    D2RL::Diagnostics::HookStatus status{.structSize = D2RL::Diagnostics::HookStatusSize};
    if (diagnostics->queryHookStatus(context, &query, &status) != D2RL::Diagnostics::Result::Success
        || status.structSize < D2RL::Diagnostics::HookStatusRequiredSize
        || status.rva != AutomapEntryRva || status.size != expected.size()
        || status.state != D2RL::Diagnostics::ModificationState::Tracked
        || status.kind != D2RL::Diagnostics::ModificationKind::InlineHook
        || status.ownerCount != 1U) return reject("MapSense ESRDIAG1: automap-route stage=hook-status-or-owner-not-admitted.");
    const bool pyre = std::memcmp(status.ownerPluginId, "pyre-lootfilter\0", 16) == 0;
    const bool celestial = std::memcmp(status.ownerPluginId,
        "celestialrayone.loot-filter\0", sizeof("celestialrayone.loot-filter")) == 0;
    const bool pd2rLootFilter = std::memcmp(status.ownerPluginId,
        "loot-filter\0", sizeof("loot-filter")) == 0;
    if (!pyre && !celestial && !pd2rLootFilter) return reject("MapSense: automap owner is not supported.");
    const auto owner = pyre ? AutomapOwner::Pyre
        : celestial ? AutomapOwner::Celestial : AutomapOwner::Pd2rLootFilter;
    std::uintptr_t target{};
    if (!JumpDestination(entry, target)) return reject("MapSense ESRDIAG1: automap-route stage=entry-jump-unrecognized.");
    HMODULE module{};
    const auto resolveModule = [&]() noexcept {
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
            | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(target), &module) != FALSE;
    };
    std::uintptr_t slot{};
    if (owner == AutomapOwner::Pd2rLootFilter) {
        bool admitted = resolveModule() && Pd2rLootFilterSlot(target, module, slot);
        for (int relay = 0; !admitted && relay < MaxRelayJumps; ++relay) {
            if (!JumpDestination(target, target))
                return reject("MapSense ESRDIAG1: automap-route stage=relay-or-module-unresolved.");
            admitted = resolveModule() && Pd2rLootFilterSlot(target, module, slot);
        }
        if (!admitted)
            return reject("MapSense ESRDIAG1: automap-route stage=callback-bytes-or-location-not-admitted.");
    } else {
        const auto findProfile = [&]() noexcept -> const AutomapHookProfile* {
            const auto rva = target - reinterpret_cast<std::uintptr_t>(module);
            for (const auto& profile : AutomapHookProfiles) {
                if (profile.owner == owner && profile.callbackRva == rva) return &profile;
            }
            return nullptr;
        };
        const auto* profile = resolveModule() ? findProfile() : nullptr;
        for (int relay = 0; profile == nullptr && relay < MaxRelayJumps; ++relay) {
            if (!JumpDestination(target, target))
                return reject("MapSense ESRDIAG1: automap-route stage=relay-or-module-unresolved.");
            profile = resolveModule() ? findProfile() : nullptr;
        }
        if (profile == nullptr || !Region(target, profile->witness.size(), true)
            || !Matches(target, profile->witness))
            return reject("MapSense ESRDIAG1: automap-route stage=callback-bytes-or-location-not-admitted.");
        slot = reinterpret_cast<std::uintptr_t>(module) + profile->slotRva;
    }
    // D2RLoader 1.4.2 hands out a jump to the trampoline instead of the trampoline itself.
    const auto reachesNative = [&](std::uintptr_t address) noexcept {
        return NativeTrampoline(address, entry, expected)
            || (JumpDestination(address, address) && NativeTrampoline(address, entry, expected));
    };
    MEMORY_BASIC_INFORMATION slotInfo{};
    void* original{};
    if (VirtualQuery(reinterpret_cast<void*>(slot), &slotInfo, sizeof(slotInfo)) != sizeof(slotInfo)
        || slotInfo.AllocationBase != module
        || slot % alignof(void*) != 0 || !Region(slot, sizeof(void*), false, true)
        || !Read(slot, &original, sizeof(original))
        || !reachesNative(reinterpret_cast<std::uintptr_t>(original)))
        return reject("MapSense ESRDIAG1: automap-route stage=original-slot-or-trampoline-not-admitted.");
    route = {reinterpret_cast<void**>(slot), original, module, owner};
    return true;
}

auto InstallAutomapHookRoute(const D2RL::PluginContext* context,
        std::span<const std::uint8_t> expected, const AutomapHookRoute& route,
        AutomapPass callback, AutomapPass& original, AutomapPass observationOnly) noexcept -> bool {
    if (Attached.slot != nullptr) return false;
    if (route.slot == nullptr) {
        return context->InstallInlineHook(AutomapEntryRva, expected.data(),
            static_cast<std::uint32_t>(expected.size()), callback, &original);
    }
    // Revalidate immediately before attaching. Publish the pass-through pointer
    // first so Pyre can never observe a callback with an uninitialized original.
    AutomapHookRoute current{};
    if (!QualifyAutomapHookRoute(context, expected, current)
        || current.slot != route.slot || current.original != route.original
        || current.ownerModule != route.ownerModule || current.owner != route.owner) return false;
    void* replacement = reinterpret_cast<void*>(callback);
    // Celestial and PD2R's loot filter call the original first and may rely on its return
    // value, so they get the returning bridge: native pass, its result kept, then observation.
    const bool returning = route.owner == AutomapOwner::Celestial
        || route.owner == AutomapOwner::Pd2rLootFilter;
    if (returning) {
        if (observationOnly == nullptr) return false;
        ReturningOriginal.store(reinterpret_cast<ReturningAutomapPass>(route.original), std::memory_order_release);
        ReturningObserver.store(observationOnly, std::memory_order_release);
        replacement = reinterpret_cast<void*>(&ReturningBridge);
    } else {
        original = reinterpret_cast<AutomapPass>(route.original);
    }
    if (!ExchangeAutomapSlot(route.slot, route.original, replacement)) {
        if (returning)
            ReturningObserver.store(nullptr, std::memory_order_release);
        return false;
    }
    Attached = route;
    AttachedCallback = replacement;
    context->LogInfo(route.owner == AutomapOwner::Celestial
        ? "MapSense: validated CelestialRayOne Loot Filter automap bridge attached; loot filter retains the native hook."
        : route.owner == AutomapOwner::Pd2rLootFilter
        ? "MapSense: validated PD2R loot-filter automap bridge attached; loot filter retains the native hook."
        : "MapSense: validated Pyre automap original-call bridge attached; Pyre retains the native hook.");
    return true;
}

void RestoreAutomapHookRoute() noexcept {
    if (Attached.slot == nullptr) return;
    ReturningObserver.store(nullptr, std::memory_order_release);
    (void)ExchangeAutomapSlot(Attached.slot,
        AttachedCallback, Attached.original);
    Attached = {};
    AttachedCallback = nullptr;
}

} // namespace RuffnecKk::MapSense::Detail
