#include "activation.hpp"
#include "admission.hpp"
#include <D2RLPlugin/mutations.h>
#include <D2RLPlugin/stats.h>
#include <intrin.h>
#include <atomic>
#include <cstdio>

namespace {
using namespace instant_auras;
namespace N = instant_auras::native;
using Unit = void;
using Game = void;
using SendFn = void(*)(Game*, Unit*, uint32_t) noexcept;
using PlaceFn = void(*)(Game*, Unit*, int32_t, int32_t) noexcept;
SendFn originalSend{};
PlaceFn originalPlace{};
const D2RL::PluginContext* context{};
const D2RL::StatService* stats{};
uintptr_t base{};
std::atomic_bool active{};
std::atomic_uint starts{}, skips{}, declines{}, unknownCallers{};

template<class T> T At(uintptr_t rva) noexcept { return reinterpret_cast<T>(base+rva); }
template<class T> T Value(const void* pointer, size_t offset) noexcept {
    T result{}; (void)Read(pointer, offset, result); return result;
}
// The list is borrowed only during this call. Never retain an event pointer:
// PeriodicSkillEvent deletes/replaces the timer through the native scheduler.
Timer RightTimer(Unit* merc) noexcept {
    Timer result{};
    auto* event = At<void*(*)(Unit*) noexcept>(N::EventListRva)(merc);
    unsigned matches{};
    for (unsigned count = 0; event && count < 1024; ++count) {
        if (Value<Unit*>(event, 8) != merc) return {};
        if (Value<uint8_t>(event, 0) == 8 && Value<int32_t>(event, 0x18) == -1 &&
            (Value<uint16_t>(event, 2) & 8) == 0) {
            ++matches;
            result.counter = Value<int32_t>(event, 0x1C);
            result.extra = Value<int32_t>(event, 0x20);
        }
        event = Value<void*>(event, 0x38);
    }
    result.unique = event == nullptr && matches == 1 && ValidCounter(result.counter);
    return result;
}
int32_t RightId(Unit* merc) noexcept {
    auto* skill = At<void*(*)(Unit*) noexcept>(N::RightSkillRva)(merc);
    return skill ? At<int32_t(*)(void*) noexcept>(N::SkillIdRva)(skill) : -1;
}
void Diagnose(const char* event, Unit* merc, int32_t skill) noexcept {
    char line[192]{};
    std::snprintf(line, sizeof(line), "InstantMercenaryAuras: %s merc=%u skill=%d.", event,
        Value<uint32_t>(merc, 8), skill);
    context->LogInfo(line);
}
// Rate-limited, so a recurring decline cannot flood the log.
void Decline(const char* reason, Unit* merc, int32_t value = -1) noexcept {
    if (++declines > 8) return;
    char line[192]{};
    std::snprintf(line, sizeof(line), "InstantMercenaryAuras: declined (%s) merc=%u value=%d.", reason,
        merc ? Value<uint32_t>(merc, 8) : 0u, value);
    context->LogInfo(line);
}
Unit* LivingHireling(Game* game, Unit* owner) noexcept {
    return At<Unit*(*)(Game*, Unit*, int32_t, int32_t) noexcept>(N::PetRva)(game, owner, 7, 0);
}
void* Room(Unit* unit) noexcept {
    return At<void*(*)(Unit*) noexcept>(N::RoomRva)(unit);
}
void Ready(Game* game, Unit* owner, Unit* merc, const char* trigger) noexcept {
    if (!game || !owner || !merc) { Decline("no living hireling", merc); return; }
    if (Value<uint32_t>(merc, 0) != 1) { Decline("hireling is not a monster unit", merc); return; }
    const auto mode = At<uint32_t(*)(Unit*) noexcept>(N::ModeRva)(merc);
    if (mode == 0 || mode == 12 || !Room(merc)) { Decline("hireling dead or not placed", merc, static_cast<int32_t>(mode)); return; }
    int32_t level{};
    if (stats->readUnitStat(context, merc, 12, 0, D2RL::Stats::ValueKind::Effective, &level) !=
        D2RL::Stats::Result::Success || level < 1) {
        if (++declines <= 8) Diagnose("StatService hireling level unavailable", merc, -1);
        return;
    }
    const auto bank = Value<uint8_t>(game, 0x106);
    if (bank >= 4) { Decline("difficulty out of range", merc, bank); return; }
    auto* info = At<const void*(*)(Unit*, int32_t) noexcept>(N::PetInfoRva)(owner, Value<int32_t>(merc, 8));
    if (!info) { Decline("pet record missing", merc); return; }
    const auto hireId = Value<int32_t>(info, 8);
    if (hireId < 0 || hireId >= 256) { Decline("hire id out of range", merc, hireId); return; }
    auto* row = At<const void*(*)(uint8_t, int32_t, int32_t, int32_t) noexcept>(N::HireRecordRva)(
        bank, bank != 1, hireId, level);
    if (!row || Value<int32_t>(row, 4) != hireId) { Decline("hireling row lookup failed", merc, hireId); return; }

    const auto rightId = RightId(merc);
    const auto existingTimer = RightTimer(merc);
    Snapshot snapshot{.ready=true};
    for (size_t slot = 0; slot != snapshot.assigned.size(); ++slot) {
        const auto id = Value<int32_t>(row, 0x90+4*slot);
        if (id <= 0) continue;
        auto* skillRow = At<const void*(*)(uint8_t, int32_t) noexcept>(N::SkillsRva)(bank, id);
        if (!skillRow || (Value<uint8_t>(skillRow, 0x24) & 0x20) == 0) continue;
        const auto possessed = At<void*(*)(Unit*, int32_t, int32_t) noexcept>(N::SkillByIdRva)(merc, id, -1) != nullptr;
        snapshot.assigned[slot] = {id, true, possessed, rightId == id && existingTimer.unique};
    }
    const auto result = EnsureAssignedAura(snapshot, [&](int32_t id) noexcept {
        auto* skillRow = At<const void*(*)(uint8_t, int32_t) noexcept>(N::SkillsRva)(bank, id);
        const bool immediate = (Value<uint8_t>(skillRow, 0x25) & 0x80) != 0;
        At<void(*)(Unit*, int32_t, int32_t, int32_t) noexcept>(N::AssignRva)(merc, 0, id, -1);
        const auto timer = RightTimer(merc);
        const bool finished = FinishActivation(RightId(merc) == id, immediate, timer,
            [&](int32_t counter, int32_t extra) noexcept {
                // Arg3 is the custom ID, not event type 8. Arg5 is part of the
                // actual callback ABI even though its right-aura branch ignores it.
                At<void(*)(Game*, Unit*, int32_t, int32_t, int32_t) noexcept>(N::PeriodicRva)(game, merc, -1, counter, extra);
            });
        if (finished && ++starts <= 32) {
            char event[112]{};
            std::snprintf(event, sizeof(event), "%s: %s via StatService level %d", trigger,
                immediate ? "native immediate aura started" : "first native pulse dispatched", level);
            Diagnose(event, merc, id);
        }
        return finished;
    });
    if (result == Result::AlreadyActive && ++skips <= 8)
        Diagnose("already-active aura kept its timer", merc, rightId);
    else if ((result == Result::Declined || result == Result::Ambiguous) && ++declines <= 8)
        Diagnose(result == Result::Ambiguous ? "multiple assigned auras declined" : "native activation declined", merc, -1);
}

void SendMercStats(Game* game, Unit* owner, uint32_t flags) noexcept {
    const auto caller = reinterpret_cast<uintptr_t>(_ReturnAddress()) - base;
    originalSend(game, owner, flags);
    if (!active.load(std::memory_order_acquire) || !game || !owner) return;
    const char* trigger{};
    switch (caller) {
    case 0x53C1D3: trigger = "resurrection"; break;
    case 0x544D82: trigger = "hire"; break;
    case 0x42160C:
    case 0x52EF8F: trigger = "save entry stat sync"; break;
    default:
        if (++unknownCallers <= 4) {
            char line[112]{};
            std::snprintf(line, sizeof(line), "InstantMercenaryAuras: stat send from unlisted caller 0x%llX ignored.",
                static_cast<unsigned long long>(caller));
            context->LogInfo(line);
        }
        return;
    }
    Ready(game, owner, LivingHireling(game, owner), trigger);
}
void PlaceOwnedPets(Game* game, Unit* owner, int32_t x, int32_t y) noexcept {
    // The initial player placement call is followed by synchronous pet
    // placement. Scope this to the living hireling's first room transition.
    const auto caller = reinterpret_cast<uintptr_t>(_ReturnAddress()) - base;
    uint32_t id{};
    const bool placementSite = caller == N::EntryPlaceCallRva+0x11 || caller == N::RestorePlaceCallRva+0x11;
    auto* merc = active.load(std::memory_order_acquire) && placementSite && game && owner
        ? LivingHireling(game, owner) : nullptr;
    const bool entering = merc && !Room(merc) && Read(merc, 8, id);
    originalPlace(game, owner, x, y);
    if (!entering) return;
    auto* placed = LivingHireling(game, owner);
    uint32_t placedId{};
    if (placed != merc || !Read(placed, 8, placedId) || placedId != id || !Room(placed)) return;
    Ready(game, owner, placed, "save entry room placement");
}

bool InstallReadinessHooks(const D2RL::MutationService& mutations) noexcept {
    using D2RL::Mutations::Result;
    using namespace D2RL::Mutations;
    TransactionHandle transaction{};
    if (mutations.beginTransaction(context, &transaction) != Result::Success) return false;
    const InlineHookRequest send{.structSize=InlineHookRequestSize, .rva=N::SendMercStatsRva,
        .expected=N::SendMercStatsBytes, .expectedSize=18, .target=reinterpret_cast<void*>(&SendMercStats)};
    // Pet placement is redirected at its two entry callers, not hooked at 0x500A40: another plugin may own that
    // entry (pd2rX's Bind and Summon does). PlaceOwnedPets then calls the live entry, so such a hook still runs.
    const RelayRequest relay{.structSize=RelayRequestSize, .target=reinterpret_cast<const void*>(&PlaceOwnedPets)};
    OperationHandle sendHandle{}, relayHandle{}, entryHandle{}, restoreHandle{};
    uint64_t relayRva{};
    if (mutations.stageInlineHook(context, transaction, &send, &sendHandle) != Result::Success ||
        mutations.stageRelay(context, transaction, &relay, &relayHandle, &relayRva) != Result::Success || !relayRva) {
        mutations.cancelTransaction(context, transaction);
        return false;
    }
    const Rel32PatchRequest entry{.structSize=Rel32PatchRequestSize, .rva=N::EntryPlaceSiteRva,
        .expected=N::EntryPlaceCallBytes+0xC, .expectedSize=5, .kind=D2RL::Rel32PatchKind::Call,
        .targetRva=relayRva, .size=5};
    const Rel32PatchRequest restore{.structSize=Rel32PatchRequestSize, .rva=N::RestorePlaceSiteRva,
        .expected=N::RestorePlaceCallBytes+0xC, .expectedSize=5, .kind=D2RL::Rel32PatchKind::Call,
        .targetRva=relayRva, .size=5};
    if (mutations.stageRel32Patch(context, transaction, &entry, &entryHandle) != Result::Success ||
        mutations.stageRel32Patch(context, transaction, &restore, &restoreHandle) != Result::Success) {
        mutations.cancelTransaction(context, transaction);
        return false;
    }
    CommitResult committed{.structSize=CommitResultSize};
    const auto status = mutations.commit(context, transaction, &committed);
    if (status != Result::Success || committed.result != Result::Success) {
        char message[160]{};
        std::snprintf(message, sizeof(message), "InstantMercenaryAuras mutation commit failed: status=%u result=%u reason=%u.",
            static_cast<unsigned>(status), static_cast<unsigned>(committed.result),
            static_cast<unsigned>(committed.failureReason));
        context->LogError(message);
        return false;
    }
    void* sendOriginal{};
    if (mutations.getInlineHookOriginal(context, transaction, sendHandle, &sendOriginal) != Result::Success ||
        !sendOriginal) return false;
    originalSend = reinterpret_cast<SendFn>(sendOriginal);
    return true;
}

constexpr D2RL::PluginInfo Info{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "ruffneckk-instant-mercenary-auras",
    .name = "Instant Mercenary Auras",
    .version = "1.1.1",
    .author = "RuffnecKk",
    .description = "Activates mercenaries' assigned auras as soon as they are ready.",
    .flags = D2RL::PluginFlags::Server | D2RL::PluginFlags::NativeHooks,
};
}

D2RL_PLUGIN_EXPORT const D2RL::PluginInfo* D2RLoaderGetPluginInfo() noexcept { return &Info; }
D2RL_PLUGIN_EXPORT bool D2RLoaderLoadPlugin(const D2RL::PluginContext* ctx) noexcept {
    if (!D2RL::HasContext(ctx) || !ctx->exeBase) return false;
    context=ctx; base=ctx->exeBase;
    const auto* runtimeBuild = D2RL::GetBuildName(ctx);
    char buildMessage[192]{};
    std::snprintf(buildMessage, sizeof(buildMessage),
        "InstantMercenaryAuras: observed D2R build-name=%s; validating the complete native fingerprint.",
        runtimeBuild && runtimeBuild[0] != '\0' ? runtimeBuild : "unknown");
    ctx->LogInfo(buildMessage);
    if (!Admission(ctx).Validate()) {
        context->LogError("InstantMercenaryAuras refused: native profile or tracked aura-provider contract differs.");
        return false;
    }
    const D2RL::MutationService* mutations{};
    if (ctx->QueryService(&stats) != D2RL::ServiceQueryResult::Success ||
        !D2RL::HasStatServiceField(stats, D2RL::StatServiceRequiredSize) || !stats->readUnitStat ||
        ctx->QueryService(&mutations) != D2RL::ServiceQueryResult::Success ||
        !D2RL::HasMutationServiceField(mutations, D2RL::MutationServiceRequiredSize) ||
        !mutations->beginTransaction || !mutations->stageInlineHook || !mutations->commit ||
        !mutations->getInlineHookOriginal || !mutations->cancelTransaction ||
        !D2RL::HasMutationServiceField(mutations, D2RL::MutationServiceStageRelayFieldEnd) || !mutations->stageRelay ||
        !mutations->stageRel32Patch) {
        ctx->LogError("InstantMercenaryAuras refused: required StatService or MutationService unavailable.");
        return false;
    }
    originalPlace = At<PlaceFn>(N::PlaceOwnedPetsRva);  // the live entry, including another plugin's hook
    if (!InstallReadinessHooks(*mutations)) {
        ctx->LogError("InstantMercenaryAuras refused: could not install the readiness hook and placement redirects.");
        return false;
    }
    active.store(true, std::memory_order_release);
    context->LogInfo("InstantMercenaryAuras: readiness hook and two placement redirects active; level reads via StatService.");
    return true;
}
D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept { active.store(false, std::memory_order_release); }
