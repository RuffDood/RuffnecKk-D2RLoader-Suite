#pragma once
#include <D2RLPlugin/api.h>
#include <Windows.h>
#include <bcrypt.h>
#include <array>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include "native_witnesses.hpp"

namespace instant_auras {
template<class T> bool Read(const void* pointer, size_t offset, T& out) noexcept {
    if (!pointer) return false;
    __try { std::memcpy(&out, static_cast<const uint8_t*>(pointer) + offset, sizeof(T)); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline bool Equal(uintptr_t address, const void* bytes, size_t size) noexcept {
    __try { return std::memcmp(reinterpret_cast<const void*>(address), bytes, size) == 0; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline bool Executable(uintptr_t address) noexcept {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<void*>(address), &info, sizeof(info)) || info.State != MEM_COMMIT ||
        (info.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    const auto p = info.Protect & 0xFF;
    return p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
}
inline bool ProviderFile(HMODULE module) noexcept {
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(module, path, static_cast<DWORD>(std::size(path)));
    if (length == 0 || length == std::size(path)) return false;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    BCRYPT_ALG_HANDLE algorithm{};
    BCRYPT_HASH_HANDLE hash{};
    std::array<UCHAR, 4096> object{};
    std::array<UCHAR, 16384> buffer{};
    std::array<UCHAR, 32> digest{};
    const std::array<UCHAR, 32> expected{
        0xD5,0xFA,0x6B,0x66,0x27,0x60,0xFD,0xAC,0x2D,0xD3,0x48,0x51,0x65,0x86,0x12,0x20,
        0x01,0xB7,0x0D,0xEC,0xFE,0x9F,0xD3,0x12,0xC1,0xF6,0x5F,0xC3,0x27,0x96,0x3C,0x12};
    bool valid = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0;
    if (valid) valid = BCryptCreateHash(algorithm, &hash, object.data(), static_cast<ULONG>(object.size()), nullptr, 0, 0) >= 0;
    while (valid) {
        DWORD count{};
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr)) { valid = false; break; }
        if (count == 0) break;
        valid = BCryptHashData(hash, buffer.data(), count, 0) >= 0;
    }
    if (valid) valid = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0 && digest == expected;
    if (hash) BCryptDestroyHash(hash);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    CloseHandle(file);
    return valid;
}
inline uintptr_t JumpTarget(uintptr_t at, uint8_t entryOpcode = 0) noexcept {
    std::array<uint8_t, 16> bytes{};
    if (!Read(reinterpret_cast<void*>(at), 0, bytes) || !Executable(at)) return 0;
    if (entryOpcode) {
        if (bytes[0] != entryOpcode) return 0;
        int32_t relative{}; std::memcpy(&relative, bytes.data()+1, 4);
        return at + 5 + relative;
    }
    if (bytes[0] == 0xFF && bytes[1] == 0x25) {
        int32_t relative{}; std::memcpy(&relative, bytes.data()+2, 4);
        uintptr_t target{};
        return Read(reinterpret_cast<void*>(at+6+relative), 0, target) ? target : 0;
    }
    if (bytes[0] == 0x48 && bytes[1] == 0xB8 && bytes[10] == 0xFF && bytes[11] == 0xE0) {
        uintptr_t target{}; std::memcpy(&target, bytes.data()+2, 8); return target;
    }
    return 0;
}

class Admission {
public:
    Admission(const D2RL::PluginContext* context) noexcept : context_(context), base_(context->exeBase) {}
    bool Validate() noexcept {
        IMAGE_DOS_HEADER dos{};
        IMAGE_NT_HEADERS64 nt{};
        if (!Read(reinterpret_cast<const void*>(base_), 0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
            dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000 ||
            !Read(reinterpret_cast<const void*>(base_), static_cast<size_t>(dos.e_lfanew), nt) ||
            nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.TimeDateStamp != native::ImageStamp) {
            context_->LogError("InstantMercenaryAuras refused: captured game image stamp differs.");
            return false;
        }
        // A complete byte profile must match; the image stamp alone cannot admit a build. Each profile is checked
        // whole, so a partial mix of the two still fails. D2RLoader 1.4.1's Core relays and call-through hooks are
        // accepted inside either profile (see CoreRelay and CallThroughEntry), so both can match on such a build.
        int matches{};
        for (int profile = 0; profile != 2; ++profile) if (Profile(profile)) ++matches;
        const uint8_t aura = 0x20, immediate = 0x80;
        const bool masks = Equal(base_+0x1D996E4, &aura, 1) && Equal(base_+0x1D996EC, &immediate, 1);
        if (matches == 0 || !masks) {
            char message[192]{};
            std::snprintf(message, sizeof(message),
                "InstantMercenaryAuras admission: complete profiles=%d, masks=%s, first mismatches=%llX/%llX.",
                matches, masks ? "valid" : "invalid", static_cast<unsigned long long>(mismatch_[0]),
                static_cast<unsigned long long>(mismatch_[1]));
            context_->LogError(message);
        }
        if (callThroughs_ || relays_) {
            char message[160]{};
            std::snprintf(message, sizeof(message),
                "InstantMercenaryAuras admission: accepted %u call-through entry hook(s) and %u D2RCore relay call(s).",
                callThroughs_, relays_);
            context_->LogInfo(message);
        }
        return matches != 0 && masks;
    }
private:
    // A changed native call that D2RLoader redirected into D2RCore through an image relay stub (D2RLoader 1.4.1
    // moved these relays; its Core reimplements the callee). Only the listed call sites qualify.
    bool CoreRelay(uintptr_t rva, const uint8_t* expected) noexcept {
        bool listed{};
        for (const auto site : native::CoreRelaySites) listed = listed || site == rva;
        if (!listed || expected[0] != 0xE8) return false;
        const auto stub = JumpTarget(base_+rva, 0xE8);
        const auto target = stub ? JumpTarget(stub) : 0;
        HMODULE core = GetModuleHandleW(L"D2RCore.dll");
        HMODULE module{};
        return core && target && Executable(target) &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(target), &module) && module == core;
    }
    // A function entry that another plugin hooked through D2RLoader, with a call-through to the original code.
    // This plugin only calls these functions through their live entry, so the other hook stays in the path.
    // The caller already knows the bytes differ, so this skips CheckExpectedBytesOrCallThrough's byte check,
    // which logs an ERROR on every mismatch, and asks Diagnostics only whether each changed part calls through.
    bool CallThroughEntry(uintptr_t rva, const uint8_t* expected) noexcept {
        const D2RL::DiagnosticsService* service{};
        if (D2RL::QueryService(context_, &service) != D2RL::ServiceQueryResult::Success ||
            !D2RL::HasDiagnosticsServiceField(service, D2RL::DiagnosticsServiceEnumerateModificationRangesFieldEnd) ||
            !service->enumerateModificationRanges) return false;
        const D2RL::Diagnostics::HookQuery query{.structSize=D2RL::Diagnostics::HookQuerySize,
            .rva=rva, .expected=expected, .expectedSize=5};
        std::array<D2RL::Diagnostics::ModificationRange, D2RL::Diagnostics::CallThroughCheckCapacity> ranges{};
        uint32_t count{};
        if (service->enumerateModificationRanges(context_, &query, ranges.data(), static_cast<uint32_t>(ranges.size()),
                &count) != D2RL::Diagnostics::Result::Success || count == 0 || count > ranges.size()) return false;
        for (uint32_t i = 0; i != count; ++i)
            if (!D2RL::Diagnostics::IsCallThroughHook(ranges[i])) return false;
        return true;
    }
    bool Transform(const native::Transform& transform, const uint8_t* expected) noexcept {
        const D2RL::DiagnosticsService* service{};
        if (context_->QueryService(&service) != D2RL::ServiceQueryResult::Success ||
            !D2RL::HasDiagnosticsServiceField(service, D2RL::DiagnosticsServiceRequiredSize) || !service->queryHookStatus) return false;
        D2RL::Diagnostics::HookQuery query{.structSize=D2RL::Diagnostics::HookQuerySize,
            .rva=transform.rva, .expected=expected, .expectedSize=static_cast<uint32_t>(transform.size)};
        D2RL::Diagnostics::HookStatus status{.structSize=D2RL::Diagnostics::HookStatusSize};
        constexpr char owner[] = "celestialrayone.left-click-auras";
        if (service->queryHookStatus(context_, &query, &status) != D2RL::Diagnostics::Result::Success ||
            status.structSize < D2RL::Diagnostics::HookStatusRequiredSize || status.rva != transform.rva ||
            status.size != transform.size || status.state != D2RL::Diagnostics::ModificationState::Tracked ||
            status.kind != (transform.inlineHook ? D2RL::Diagnostics::ModificationKind::InlineHook : D2RL::Diagnostics::ModificationKind::BytePatch) ||
            status.ownerCount != 1 || std::memcmp(status.ownerPluginId, owner, sizeof(owner)) != 0) return false;
        // MinHook writes a five-byte entry JMP. The remainder of the 22-byte
        // admission witness is untouched native code, not an exempt prefix.
        if (transform.inlineHook && !Equal(base_+transform.rva+5, expected+5, transform.size-5)) return false;
        uintptr_t target = base_+transform.rva;
        for (int hop = 0; hop != 3; ++hop) {
            target = JumpTarget(target, hop == 0 ? static_cast<uint8_t>(transform.inlineHook ? 0xE9 : 0xE8) : 0);
            if (!target || !Executable(target)) return false;
            HMODULE module{};
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(target), &module) && module != reinterpret_cast<HMODULE>(base_)) {
                for (const auto& callback : native::ProviderTargets) {
                    if (callback.site != transform.rva || target != reinterpret_cast<uintptr_t>(module)+callback.target) continue;
                    if (provider_ != module) {
                        if (!ProviderFile(module)) return false;
                        provider_ = module;
                    }
                    return Equal(target, callback.bytes, callback.size);
                }
                return false;
            }
        }
        return false;
    }
    bool Profile(int profile) noexcept {
        for (const auto& window : native::Windows) {
            const auto* expected = profile == 0 ? window.bytes : window.alternate;
            for (size_t i = 0; i < window.size;) {
                const native::Transform* owned{};
                for (const auto& transform : native::Transforms)
                    if (transform.rva == window.rva+i && i+transform.size <= window.size) owned = &transform;
                if (owned) {
                    if (!Equal(base_+owned->rva, expected+i, owned->size) && !Transform(*owned, expected+i)) {
                        mismatch_[profile]=owned->rva; return false;
                    }
                    i += owned->size;
                } else if (i == 0 && window.size >= 5 && !Equal(base_+window.rva, expected, 5) &&
                           CallThroughEntry(window.rva, expected)) {
                    if (profile == 0) ++callThroughs_;
                    i += 5;
                } else if (i+5 <= window.size && !Equal(base_+window.rva+i, expected+i, 5) &&
                           CoreRelay(window.rva+i, expected+i)) {
                    if (profile == 0) ++relays_;
                    i += 5;
                } else {
                    if (!Equal(base_+window.rva+i, expected+i, 1)) { mismatch_[profile]=window.rva+i; return false; }
                    ++i;
                }
            }
        }
        return true;
    }
    const D2RL::PluginContext* context_{};
    uintptr_t base_{};
    HMODULE provider_{};
    uintptr_t mismatch_[2]{};
    unsigned callThroughs_{};
    unsigned relays_{};
};
}
