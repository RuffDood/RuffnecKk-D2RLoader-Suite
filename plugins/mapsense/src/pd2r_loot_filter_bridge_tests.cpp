#include "automap_hook_bridge.hpp"
#include "pd2r_loot_filter_automap_witness.hpp"
#include <array>
#include <cstdio>
#include <cstring>
#include <cstdlib>

using namespace RuffnecKk::MapSense::Detail;
namespace {
int Failures{}, NativeCalls{}, ObserverCalls{}, NativeHookInstalls{};
void* SeenUnit{};
void* SeenContext{};
void* NativeUnit{};
AutomapPass Original{};
D2RL::Diagnostics::ModificationState State = D2RL::Diagnostics::ModificationState::Tracked;
D2RL::Diagnostics::ModificationKind Kind = D2RL::Diagnostics::ModificationKind::InlineHook;
std::uint32_t Owners = 1;
const char* Owner = "loot-filter";
bool DiagnosticsAvailable = true;
constexpr std::array<std::uint8_t, 32> Expected{
    0x48,0x89,0x6C,0x24,0x10,0x57,0x48,0x83,0xEC,0x40,0x48,0x8B,0xFA,0x4C,0x8D,0x44,
    0x24,0x68,0x48,0x8D,0x54,0x24,0x60,0x48,0x8B,0xE9,0xE8,0xF1,0x01,0x00,0x00,0x84};
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, #x); ++Failures; } } while(false)
void __fastcall Observe(void* unit, void* context) noexcept {
    Original(unit, context);
    SeenUnit = unit; SeenContext = context; ++ObserverCalls;
}
constexpr std::uint64_t Sentinel = 0xFEDCBA9876543201ULL;
std::uint64_t __fastcall Native(void* unit, void*, void*) noexcept { ++NativeCalls; NativeUnit = unit; return Sentinel; }
void __fastcall ObserveOnly(void* unit, void* context) noexcept {
    CHECK(NativeCalls == ObserverCalls + 1); // the native pass ran first, exactly once
    SeenUnit = unit; SeenContext = context; ++ObserverCalls;
}
void Log(const D2RL::PluginContext*, const char*) noexcept {}
bool Install(const D2RL::PluginContext*, const D2RL::InlineHookRegistration* hook) noexcept {
    ++NativeHookInstalls;
    CHECK(hook->rva == AutomapEntryRva && hook->expectedSize == Expected.size());
    *hook->original = reinterpret_cast<void*>(&Observe);
    return true;
}
D2RL::Diagnostics::Result Query(const D2RL::PluginContext*,
        const D2RL::Diagnostics::HookQuery* query, D2RL::Diagnostics::HookStatus* status) noexcept {
    status->rva = query->rva; status->size = query->expectedSize;
    status->state = State; status->kind = Kind; status->ownerCount = Owners;
    std::memcpy(status->ownerPluginId, Owner, std::strlen(Owner) + 1U);
    return D2RL::Diagnostics::Result::Success;
}
D2RL::DiagnosticsService Diagnostics{D2RL::DiagnosticsServiceSize,
    D2RL::DiagnosticsService::AbiVersion, Query};
D2RL::ServiceQueryResult Service(const D2RL::PluginContext*, D2RL::ServiceId,
        std::uint32_t, const void** result) noexcept {
    *result = &Diagnostics;
    return DiagnosticsAvailable ? D2RL::ServiceQueryResult::Success : D2RL::ServiceQueryResult::Unavailable;
}
void AbsoluteJump(std::uint8_t* at, void* target) {
    const std::array<std::uint8_t, 6> op{0xFF,0x25,0,0,0,0};
    std::memcpy(at, op.data(), op.size()); std::memcpy(at+6, &target, sizeof(target));
}
void Write(void* address, const void* bytes, std::size_t size) {
    DWORD before{}, ignored{};
    CHECK(VirtualProtect(address, size, PAGE_EXECUTE_READWRITE, &before));
    std::memcpy(address, bytes, size);
    CHECK(VirtualProtect(address, size, before, &ignored));
    FlushInstructionCache(GetCurrentProcess(), address, size);
}
}

// argv[1]: PD2R's loot-filter.dll at the SHA-256 recorded in pd2r_loot_filter_automap_witness.hpp.
int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    const auto callbackRva = Pd2rLootFilterReferenceCallbackRva;
    const auto slotRva = Pd2rLootFilterReferenceSlotRva;
    const auto dispatchRva = Pd2rLootFilterReferenceDispatchRva;
    // No DllMain, imports, game process or plugin initialization is run. Only the isolated
    // automap callback is executed; its ready flag is zero-initialized, so after the original
    // call it returns without touching the uninitialized filter state.
    const auto module = LoadLibraryExW(argv[1], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    CHECK(module != nullptr); if (!module) return 2;
    auto* image = reinterpret_cast<std::uint8_t*>(module);
    auto* fixture = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, 0xE0000,
        MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    CHECK(fixture != nullptr); if (!fixture) return 2;
    auto* entry = fixture + AutomapEntryRva;
    auto* trampoline = fixture + 0x1000;
    auto** slot = reinterpret_cast<void**>(image + slotRva);
    const auto savedSlot = *slot;
    D2RL::PluginApi api{.apiSize = D2RL::PluginApiSize,
        .logInfo = Log, .installInlineHook = Install, .queryService = Service};
    D2RL::PluginContext context{.contextSize = D2RL::PluginContextSize, .abiVersion = D2RL_PLUGIN_ABI_VERSION,
        .api = &api, .exeBase = reinterpret_cast<std::uintptr_t>(fixture)};
    AutomapHookRoute route{};
    std::memcpy(entry, Expected.data(), Expected.size());
    CHECK(QualifyAutomapHookRoute(&context, Expected, route) && route.slot == nullptr);

    // Real native prologue, then a bounded synthetic body and epilogue. Its
    // displaced prefix and resume address reproduce the hook's trampoline ABI.
    std::memcpy(trampoline, Expected.data(), 18);
    AbsoluteJump(trampoline + 18, entry + 18);
    entry[32] = 0xC0; // complete TEST AL,AL
    const std::array<std::uint8_t, 11> epilogue{
        0x48,0x8B,0x6C,0x24,0x58,0x48,0x83,0xC4,0x40,0x5F,0xC3};
    std::memcpy(entry + 33, epilogue.data(), epilogue.size());
    AbsoluteJump(entry + 0x210, reinterpret_cast<void*>(&Native));
    AbsoluteJump(entry, image + callbackRva);
    std::memset(entry + 14, 0x90, 4);
    *slot = trampoline;

    // Supply only the CFG dispatch stub needed by this isolated callback. It sits clear of
    // the entry (AutomapEntryRva is 0 here: game sites are not resolved in this process),
    // the relay at +0x800 and the trampoline at +0x1000.
    auto* dispatchStub = fixture + 0x900;
    dispatchStub[0] = 0xFF; dispatchStub[1] = 0xE0; // JMP RAX
    void* savedDispatch{};
    std::memcpy(&savedDispatch, image + dispatchRva, sizeof(savedDispatch));
    void* dispatch = dispatchStub;
    Write(image + dispatchRva, &dispatch, sizeof(dispatch));

    const bool qualified = QualifyAutomapHookRoute(&context, Expected, route);
    CHECK(qualified);
    if (!qualified) {
        *slot = savedSlot;
        Write(image + dispatchRva, &savedDispatch, sizeof(savedDispatch));
        VirtualFree(fixture, 0, MEM_RELEASE);
        FreeLibrary(module);
        std::printf("PD2R loot-filter automap bridge: FAILED\n");
        return EXIT_FAILURE;
    }
    // The slot is derived from the callback's own load, not from a fixed RVA.
    CHECK(route.slot == slot && route.original == trampoline);
    CHECK(route.owner == AutomapOwner::Pd2rLootFilter && route.ownerModule == module);
    // The returning bridge needs an observer; without one the attachment is refused.
    CHECK(!InstallAutomapHookRoute(&context, Expected, route, Observe, Original));
    CHECK(*slot == trampoline);
    CHECK(InstallAutomapHookRoute(&context, Expected, route, Observe, Original, ObserveOnly));
    CHECK(NativeHookInstalls == 0); // the loot filter's hook is never replaced
    CHECK(*slot != trampoline && *slot != reinterpret_cast<void*>(&Observe));

    auto callback = reinterpret_cast<AutomapPass>(image + callbackRva);
    callback(reinterpret_cast<void*>(0x1230), reinterpret_cast<void*>(0x4560));
    CHECK(NativeUnit == reinterpret_cast<void*>(0x1230));
    CHECK(NativeCalls == 1 && ObserverCalls == 1);
    CHECK(SeenUnit == reinterpret_cast<void*>(0x1230) && SeenContext == reinterpret_cast<void*>(0x4560));
    // The bridge hands the native result back to the loot filter unchanged.
    auto bridge = reinterpret_cast<ReturningAutomapPass>(*slot);
    CHECK(bridge(reinterpret_cast<void*>(0x1230), reinterpret_cast<void*>(0x4560)) == Sentinel);
    CHECK(NativeCalls == 2 && ObserverCalls == 2);
    RestoreAutomapHookRoute();
    CHECK(*slot == trampoline);
    callback(reinterpret_cast<void*>(0x1230), reinterpret_cast<void*>(0x4560));
    CHECK(NativeCalls == 3 && ObserverCalls == 2);

    // Loader's ordinary five-byte entry jump through a nearby absolute relay.
    // The first native instruction is exactly five bytes; the rest stays native.
    std::memcpy(entry, Expected.data(), Expected.size());
    entry[0] = 0xE9;
    const auto relative = static_cast<std::int32_t>((fixture + 0x800) - (entry + 5));
    std::memcpy(entry + 1, &relative, sizeof(relative));
    AbsoluteJump(fixture + 0x800, image + callbackRva);
    std::memcpy(trampoline, Expected.data(), 5);
    AbsoluteJump(trampoline + 5, entry + 5);
    CHECK(QualifyAutomapHookRoute(&context, Expected, route));
    CHECK(InstallAutomapHookRoute(&context, Expected, route, Observe, Original, ObserveOnly));
    NativeCalls = 0; ObserverCalls = 0;
    callback(reinterpret_cast<void*>(0x1230), reinterpret_cast<void*>(0x4560));
    CHECK(NativeCalls == 1 && ObserverCalls == 1);
    RestoreAutomapHookRoute();
    CHECK(*slot == trampoline);

    // D2RLoader 1.4.2 puts a second relay behind the first: entry E9, FF25 beside the game image,
    // FF25 in the loader's hook table, then the callback. The slot holds a jump to the trampoline
    // (both read live, #1284).
    auto* originalStub = fixture + 0x8C0;
    AbsoluteJump(originalStub, trampoline);
    *slot = originalStub;
    AbsoluteJump(fixture + 0x800, fixture + 0x840);
    AbsoluteJump(fixture + 0x840, image + callbackRva);
    CHECK(QualifyAutomapHookRoute(&context, Expected, route));
    CHECK(route.slot == slot && route.owner == AutomapOwner::Pd2rLootFilter);
    CHECK(InstallAutomapHookRoute(&context, Expected, route, Observe, Original, ObserveOnly));
    NativeCalls = 0; ObserverCalls = 0;
    callback(reinterpret_cast<void*>(0x1230), reinterpret_cast<void*>(0x4560));
    CHECK(NativeCalls == 1 && ObserverCalls == 1);
    RestoreAutomapHookRoute();
    CHECK(*slot == originalStub);
    // A stub that leads anywhere but the trampoline, or through a second jump, is refused.
    AbsoluteJump(originalStub, reinterpret_cast<void*>(&Native));
    CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    AbsoluteJump(originalStub, fixture + 0x8E0);
    AbsoluteJump(fixture + 0x8E0, trampoline);
    CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    *slot = trampoline;
    CHECK(QualifyAutomapHookRoute(&context, Expected, route));
    // A third relay, and a chain that loops, are refused.
    AbsoluteJump(fixture + 0x840, fixture + 0x880);
    AbsoluteJump(fixture + 0x880, image + callbackRva);
    CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    AbsoluteJump(fixture + 0x840, fixture + 0x800);
    CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    AbsoluteJump(fixture + 0x840, image + callbackRva);

    // Competing owners, modifications and unavailable diagnostics are rejected.
    Owner = "other-plugin"; CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    Owner = "loot-filter2"; CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    Owner = "loot-filter"; Owners = 2; CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    Owners = 1; Kind = D2RL::Diagnostics::ModificationKind::BytePatch;
    CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    Kind = D2RL::Diagnostics::ModificationKind::InlineHook;
    State = D2RL::Diagnostics::ModificationState::Untracked;
    CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
    State = D2RL::Diagnostics::ModificationState::Tracked; DiagnosticsAvailable = false;
    CHECK(!QualifyAutomapHookRoute(&context, Expected, route)); DiagnosticsAvailable = true;
    entry[25] ^= 1; CHECK(!QualifyAutomapHookRoute(&context, Expected, route)); entry[25] ^= 1;
    trampoline[0] ^= 1; CHECK(!QualifyAutomapHookRoute(&context, Expected, route)); trampoline[0] ^= 1;

    // A changed skeleton byte (MOV RDI,RCX before the original call) is refused; a changed
    // masked byte (the frame size) is a rebuild and still admitted.
    for (const std::size_t offset : {std::size_t{52}, std::size_t{56}, std::size_t{71}}) {
        const auto saved = image[callbackRva + offset];
        const auto bad = static_cast<std::uint8_t>(saved ^ 1);
        Write(image + callbackRva + offset, &bad, 1);
        CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
        Write(image + callbackRva + offset, &saved, 1);
    }
    {
        const auto saved = image[callbackRva + 28];
        const auto rebuilt = static_cast<std::uint8_t>(saved + 1);
        Write(image + callbackRva + 28, &rebuilt, 1);
        CHECK(QualifyAutomapHookRoute(&context, Expected, route));
        Write(image + callbackRva + 28, &saved, 1);
    }
    // A slot displacement that leaves the owner's trampoline is refused.
    {
        std::int32_t displacement{};
        std::memcpy(&displacement, image + callbackRva + Pd2rLootFilterSlotDisplacementOffset, sizeof(displacement));
        const std::int32_t moved = displacement + 8;
        Write(image + callbackRva + Pd2rLootFilterSlotDisplacementOffset, &moved, sizeof(moved));
        CHECK(!QualifyAutomapHookRoute(&context, Expected, route));
        Write(image + callbackRva + Pd2rLootFilterSlotDisplacementOffset, &displacement, sizeof(displacement));
    }
    CHECK(QualifyAutomapHookRoute(&context, Expected, route));
    *slot = reinterpret_cast<void*>(&Native);
    CHECK(!InstallAutomapHookRoute(&context, Expected, route, Observe, Original, ObserveOnly));
    CHECK(*slot == reinterpret_cast<void*>(&Native)); // no clobber on attachment race
    *slot = trampoline;
    CHECK(QualifyAutomapHookRoute(&context, Expected, route));
    CHECK(InstallAutomapHookRoute(&context, Expected, route, Observe, Original, ObserveOnly));
    *slot = reinterpret_cast<void*>(&Native); RestoreAutomapHookRoute();
    CHECK(*slot == reinterpret_cast<void*>(&Native)); // no clobber on restoration race
    *slot = savedSlot;
    Write(image + dispatchRva, &savedDispatch, sizeof(savedDispatch));

    VirtualFree(fixture, 0, MEM_RELEASE); FreeLibrary(module);
    std::printf("PD2R loot-filter automap bridge: %s\n", Failures ? "FAILED" : "PASS");
    return Failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
