#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace RuffnecKk::MapSense::Detail {

// Head of the automap callback in PD2R's loot-filter.dll (plugin id "loot-filter"),
// read from the build pd2rX ships at SHA-256
// b0208fe69084a9c4754620413737b2f0e85d76b65d0c72af05575b7c5aba838b (callback RVA 0x20B50).
// PD2R rebuilds this DLL often, so the witness is the instruction skeleton only: every
// RIP displacement, frame size and branch distance is masked, and the original-call slot is
// read from the callback's own load instruction instead of a fixed RVA.
//
//   +0   mov [rsp+18h],rbx; push rbp,rsi,rdi,r12-r15
//   +16  lea rbp,[rsp-disp32]          (masked)
//   +24  sub rsp,imm32                 (masked)
//   +31  mov rax,[rip+cookie]          (masked)
//   +38  xor rax,rsp
//   +41  mov [rbp+disp32],rax          (masked)
//   +48  mov r13,rdx; mov rdi,rcx      (arguments are not touched before the call)
//   +54  mov rax,[rip+slot]            (slot = callback + 61 + disp32)
//   +61  test rax,rax; je skip         (masked)
//   +70  call [rip+guard_dispatch]     (calls RAX with RCX/RDX unchanged)
//
// The callback therefore forwards (unit, context) to its original-call slot once, first,
// before any of its own work. MapSense replaces that slot, never the game hook.
inline constexpr std::size_t Pd2rLootFilterSlotLoadOffset = 54;
inline constexpr std::size_t Pd2rLootFilterSlotDisplacementOffset = 57;
inline constexpr std::size_t Pd2rLootFilterSlotLoadEnd = 61;
inline constexpr std::size_t Pd2rLootFilterDispatchDisplacementOffset = 72;
inline constexpr std::size_t Pd2rLootFilterDispatchCallEnd = 76;

// 0x100 marks a masked byte.
inline constexpr std::array<std::uint16_t, 76> Pd2rLootFilterCallbackSkeleton{
    0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55,
    0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0x100, 0x100, 0x100, 0x100,
    0x48, 0x81, 0xEC, 0x100, 0x100, 0x100, 0x100, 0x48, 0x8B, 0x05, 0x100, 0x100,
    0x100, 0x100, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0x100, 0x100, 0x100, 0x100,
    0x4C, 0x8B, 0xEA, 0x48, 0x8B, 0xF9, 0x48, 0x8B, 0x05, 0x100, 0x100, 0x100,
    0x100, 0x48, 0x85, 0xC0, 0x0F, 0x84, 0x100, 0x100, 0x100, 0x100, 0xFF, 0x15,
    0x100, 0x100, 0x100, 0x100};

// Fixture values for the regression test against the SHA-256 build above.
inline constexpr std::uintptr_t Pd2rLootFilterReferenceCallbackRva = 0x20B50;
inline constexpr std::uintptr_t Pd2rLootFilterReferenceSlotRva = 0xA7A40;
inline constexpr std::uintptr_t Pd2rLootFilterReferenceDispatchRva = 0x79540;

} // namespace RuffnecKk::MapSense::Detail
