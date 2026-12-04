#include "tracked_native_transform_compat.hpp"

#include <cstdlib>
#include <iostream>

namespace {

int Failures{};

void Check(bool condition, const char* expression, int line) {
    if (condition) return;
    std::cerr << "FAIL line " << line << ": " << expression << '\n';
    ++Failures;
}

#define CHECK(expression) Check(static_cast<bool>(expression), #expression, __LINE__)

using Entry = std::array<std::uint8_t, RuffnecKk::MapSense::Detail::ClientUnitHashLookupDisplacedBytes>;

} // namespace

int main() {
    using namespace RuffnecKk::MapSense::Detail;

    constexpr std::array<std::uint8_t, 41> original{
        0x48,0x63,0xC2,0x48,0x8B,0x04,0xC1,0x48,0x85,0xC0,0x74,
        0x1A,0x44,0x39,0x40,0x08,0x75,0x05,0x44,0x39,0x08,0x74,
        0x11,0x48,0x8B,0x88,0x58,0x01,0x00,0x00,0x48,0x8B,0xC1,
        0x48,0x85,0xC9,0xEB,0xE4,0x33,0xC0,0xC3};
    constexpr std::uintptr_t base = 0x140000000U;
    constexpr std::uintptr_t entryAddress = base + ClientUnitHashLookupRva;

    // Untouched game code.
    Entry live{};
    std::copy_n(original.begin(), live.size(), live.begin());
    auto entry = ClassifyFunctionEntry(live, std::span<const std::uint8_t>{original}.first(live.size()), entryAddress);
    CHECK(entry.kind == FunctionEntryKind::Original);

    // D2RLoader 1.3.1 detour (dump 6ab3782c): jmp to its guard at +0x3E2DB60.
    live = {0xE9, 0xEB, 0xE8, 0xD8, 0x03, 0x90, 0x90};
    entry = ClassifyFunctionEntry(live, std::span<const std::uint8_t>{original}.first(live.size()), entryAddress);
    CHECK(entry.kind == FunctionEntryKind::JumpRel32);
    CHECK(entry.address == base + 0x3E2DB60U);

    // D2RLoader 1.4.0 preview.9 detour (dump 69a774a9): the same guard, moved to +0x3E2EAE0.
    live = {0xE9, 0x6B, 0xF8, 0xD8, 0x03, 0x90, 0x90};
    entry = ClassifyFunctionEntry(live, std::span<const std::uint8_t>{original}.first(live.size()), entryAddress);
    CHECK(entry.kind == FunctionEntryKind::JumpRel32);
    CHECK(entry.address == base + 0x3E2EAE0U);

    // A backwards jump (another plugin's trampoline below the image).
    live = {0xE9, 0x00, 0x00, 0x00, 0x80, 0x90, 0x90};
    entry = ClassifyFunctionEntry(live, std::span<const std::uint8_t>{original}.first(live.size()), entryAddress);
    CHECK(entry.kind == FunctionEntryKind::JumpRel32);
    CHECK(entry.address == entryAddress + 5U - 0x80000000U);

    // jmp [rip+disp32]: the slot it reads is reported, not a target.
    live = {0xFF, 0x25, 0x10, 0x00, 0x00, 0x00, 0x90};
    entry = ClassifyFunctionEntry(live, std::span<const std::uint8_t>{original}.first(live.size()), entryAddress);
    CHECK(entry.kind == FunctionEntryKind::JumpIndirect);
    CHECK(entry.address == entryAddress + 6U + 0x10U);

    // Anything else at the entry is refused.
    live = {0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC};
    CHECK(ClassifyFunctionEntry(live, std::span<const std::uint8_t>{original}.first(live.size()), entryAddress).kind
        == FunctionEntryKind::Unknown);
    std::copy_n(original.begin(), live.size(), live.begin());
    for (auto& byte : live) {
        byte ^= 1U;
        const auto changed = ClassifyFunctionEntry(live, std::span<const std::uint8_t>{original}.first(live.size()), entryAddress);
        CHECK(changed.kind != FunctionEntryKind::Original);
        byte ^= 1U;
    }

    // Executable-memory checks see the real process.
    CHECK(IsExecutableAddress(reinterpret_cast<const void*>(&std::exit)));
    CHECK(!IsExecutableAddress(nullptr));
    CHECK(!IsExecutableAddress(reinterpret_cast<const void*>(&original)));
    CHECK(IsReadableAddress(&original, sizeof(original)));
    CHECK(!IsReadableAddress(reinterpret_cast<const void*>(std::uintptr_t{0x10U}), 8U));

    std::cout << (Failures == 0 ? "PASS" : "FAILED") << '\n';
    return Failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
