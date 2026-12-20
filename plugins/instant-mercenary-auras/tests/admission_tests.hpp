#pragma once
#include "../src/admission.hpp"
#include <cassert>
#include <cstring>

namespace admission_fixture {
inline unsigned owners = 1;
inline bool correctOwner = true;
inline bool ownerSuffix = false;
inline D2RL::Diagnostics::Result Query(const D2RL::PluginContext*, const D2RL::Diagnostics::HookQuery* q,
                                     D2RL::Diagnostics::HookStatus* s) noexcept {
    s->rva=q->rva; s->size=q->expectedSize;
    s->state=D2RL::Diagnostics::ModificationState::Tracked;
    s->kind=q->rva == 0x437460 ? D2RL::Diagnostics::ModificationKind::InlineHook : D2RL::Diagnostics::ModificationKind::BytePatch;
    s->ownerCount=owners;
    strcpy_s(s->ownerPluginId, ownerSuffix ? "celestialrayone.left-click-auras-extra" :
        correctOwner ? "celestialrayone.left-click-auras" : "unexpected-owner");
    return D2RL::Diagnostics::Result::Success;
}
inline const D2RL::DiagnosticsService diagnostics{sizeof(D2RL::DiagnosticsService), 1, Query};
inline D2RL::ServiceQueryResult Service(const D2RL::PluginContext*, D2RL::ServiceId id, uint32_t version, const void** out) noexcept {
    if (id != D2RL::ServiceId::Diagnostics || version != 1) return D2RL::ServiceQueryResult::Unavailable;
    *out=&diagnostics; return D2RL::ServiceQueryResult::Success;
}
inline void TestAdmission() {
    using namespace instant_auras;
    namespace N = instant_auras::native;
    auto* memory = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x2000000, MEM_COMMIT|MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    assert(memory);
    D2RL::PluginApi api{.apiSize=D2RL::PluginApiSize}; api.queryService=Service;
    D2RL::PluginContext ctx{.contextSize=D2RL::PluginContextSize, .api=&api};
    ctx.exeBase=reinterpret_cast<uintptr_t>(memory);
    auto fill = [&](bool alternate) {
        std::memset(memory, 0, 0x2000000);
        for (const auto& w : N::Windows) std::memcpy(memory+w.rva, alternate ? w.alternate : w.bytes, w.size);
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(memory);
        dos->e_magic = IMAGE_DOS_SIGNATURE;
        dos->e_lfanew = 0x100;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(memory + dos->e_lfanew);
        nt->Signature = IMAGE_NT_SIGNATURE;
        nt->FileHeader.TimeDateStamp = 0x69A774A9;
        memory[0x1D996E4]=0x20; memory[0x1D996EC]=0x80;
    };
    for (bool alternate : {false, true}) {
        fill(alternate);
        ctx.buildName="Unknown distribution";
        assert(Admission(&ctx).Validate());
        for (const auto& w : N::Windows) {
            memory[w.rva] ^= 1;
            ctx.buildName="Known Steam or Battle.net label";
            assert(!Admission(&ctx).Validate());
            memory[w.rva] ^= 1;
        }
        memory[0x1D996EC]=0;
        assert(!Admission(&ctx).Validate());
    }
    fill(true);
    assert(Admission(&ctx).Validate());
    reinterpret_cast<IMAGE_NT_HEADERS64*>(memory + 0x100)->FileHeader.TimeDateStamp++;
    assert(!Admission(&ctx).Validate());
    fill(false);
    // A partial mix of the two byte profiles must not select either profile.
    std::memcpy(memory+N::PeriodicRva, N::PeriodicAlternate, sizeof(N::PeriodicAlternate));
    assert(!Admission(&ctx).Validate());
    fill(false);

    // Map the preserved provider solely as a local inspection fixture: this flag
    // skips DllMain, imports and all plugin exports. No provider code is executed.
    HMODULE provider=LoadLibraryExW(INSTANT_AURAS_PROVIDER_PATH, nullptr, DONT_RESOLVE_DLL_REFERENCES);
    assert(provider);
    for (size_t i=0; i<N::Transforms.size(); ++i) {
        const auto& t=N::Transforms[i];
        const N::ProviderTarget* expected{};
        for (const auto& candidate : N::ProviderTargets) if (candidate.site == t.rva) expected=&candidate;
        assert(expected);
        const uintptr_t destination=reinterpret_cast<uintptr_t>(provider)+expected->target;
        auto* relay=memory+0x1800000+32*i;
        relay[0]=0x48; relay[1]=0xB8; std::memcpy(relay+2, &destination, 8); relay[10]=0xFF; relay[11]=0xE0;
        const auto relative=static_cast<int32_t>(relay-(memory+t.rva+5));
        memory[t.rva]=t.inlineHook ? 0xE9 : 0xE8;
        std::memcpy(memory+t.rva+1, &relative, 4);
    }
    assert(Admission(&ctx).Validate());
    ownerSuffix=true; assert(!Admission(&ctx).Validate()); ownerSuffix=false;
    correctOwner=false; assert(!Admission(&ctx).Validate()); correctOwner=true;
    owners=2; assert(!Admission(&ctx).Validate()); owners=1;
    memory[0x437466] ^= 1; assert(!Admission(&ctx).Validate()); memory[0x437466] ^= 1;
    memory[0x437460]=0xE8; assert(!Admission(&ctx).Validate()); memory[0x437460]=0xE9;
    memory[0x438AEF]=0xE9; assert(!Admission(&ctx).Validate()); memory[0x438AEF]=0xE8;
    // Executable targets inside the right DLL still need the exact proved callback.
    const uintptr_t wrongTarget=reinterpret_cast<uintptr_t>(provider)+N::ProviderTargets[0].target+1;
    std::memcpy(memory+0x1800000+2, &wrongTarget, 8);
    assert(!Admission(&ctx).Validate());
    FreeLibrary(provider);
    assert(VirtualFree(memory, 0, MEM_RELEASE));
}
}
using admission_fixture::TestAdmission;
