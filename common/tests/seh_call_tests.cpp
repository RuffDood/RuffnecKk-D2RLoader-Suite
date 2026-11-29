// RuffnecKk::SehCall: a fault inside the guard is caught in the shipped build configuration (MSVC,
// and the mingw build where seh_call.c is compiled for the msvc target with -fasync-exceptions).
// Run under wine for the mingw build.

#include <RuffnecKk/seh_call.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(_MSC_VER) && !defined(__clang__)
#define SEH_TEST_NOINLINE __declspec(noinline)
#else
#define SEH_TEST_NOINLINE __attribute__((noinline))
#endif

namespace {

int Failures{};

void Expect(bool condition, const char* what) {
    std::printf("%s %s\n", condition ? "ok  " : "FAIL", what);
    if (!condition) ++Failures;
}

// Addresses in the first page are never mapped on Windows.
auto BadPointer() noexcept -> std::uintptr_t {
    static volatile std::uintptr_t value = 0x10U;
    return value;
}

SEH_TEST_NOINLINE auto ReadNoexceptLeaf(const volatile std::int32_t* address) noexcept -> std::int32_t {
    return *address;
}

SEH_TEST_NOINLINE auto ReadMayThrow(const volatile std::int32_t* address) -> std::int32_t {
    return *address;
}
using ReadFn = std::int32_t (*)(const volatile std::int32_t*);
volatile ReadFn OpaqueRead = ReadMayThrow;
const volatile std::int32_t ReadableValue = 3;

SEH_TEST_NOINLINE auto ReadNoexceptCalling(const volatile std::int32_t* address) noexcept -> std::int32_t {
    // A noexcept frame calling something that may throw carries a terminate table under the C++
    // personality; the fault has to unwind through it to reach the guard.
    return OpaqueRead(address) + 1;
}

SEH_TEST_NOINLINE void CopyNoexcept(void* destination, const void* source, std::size_t size) noexcept {
    std::memcpy(destination, source, size);
}

// The fault is at a plain load in a noexcept frame that also makes calls: the frame has unwind
// tables, but the faulting instruction is outside every call site in them.
SEH_TEST_NOINLINE auto ReadNoexceptBetweenCalls(const volatile std::int32_t* address) noexcept -> std::int32_t {
    const std::int32_t before = OpaqueRead(&ReadableValue);
    const std::int32_t value = *address;
    return before + value + OpaqueRead(&ReadableValue);
}

// The same with an object that has a destructor in the faulting frame.
SEH_TEST_NOINLINE auto ReadWithCleanup(const volatile std::int32_t* address) -> std::int32_t {
    std::vector<std::int32_t> values(static_cast<std::size_t>(OpaqueRead(&ReadableValue)));
    const std::int32_t value = *address;
    values.push_back(value);
    return static_cast<std::int32_t>(values.size()) + OpaqueRead(&ReadableValue);
}

// The same inside try/catch (...) in a noexcept frame.
SEH_TEST_NOINLINE auto ReadInsideCatchAll(const volatile std::int32_t* address) noexcept -> std::int32_t {
    try {
        std::vector<std::int32_t> values(static_cast<std::size_t>(OpaqueRead(&ReadableValue)));
        const std::int32_t value = *address;
        values.push_back(value);
        return static_cast<std::int32_t>(values.size()) + OpaqueRead(&ReadableValue);
    } catch (...) {
        return -1;
    }
}

using NativeFn = void (*)(void*);
SEH_TEST_NOINLINE void WriteThroughPointer(void* address) {
    *static_cast<volatile std::int32_t*>(address) = 1;
}

} // namespace

int main() {
    const auto* const bad = reinterpret_cast<const volatile std::int32_t*>(BadPointer());

    std::int32_t value = 7;
    Expect(RuffnecKk::SehCall([&] { value = 42; }) && value == 42, "a body that returns reports true");

    value = -1;
    Expect(!RuffnecKk::SehCall([&] { value = *bad; }) && value == -1, "a load fault inside the guard is caught");

    Expect(!RuffnecKk::SehCall([&] { value = ReadNoexceptLeaf(bad); }), "a fault in a noexcept leaf callee is caught");
    Expect(!RuffnecKk::SehCall([&] { value = ReadNoexceptCalling(bad); }), "a fault in a noexcept callee that calls is caught");

    Expect(!RuffnecKk::SehCall([&] { value = ReadNoexceptBetweenCalls(bad); }),
        "a load fault between the calls of a noexcept callee is caught");
    Expect(!RuffnecKk::SehCall([&] { value = ReadWithCleanup(bad); }),
        "a load fault in a callee that owns an object is caught");
    Expect(!RuffnecKk::SehCall([&] { value = ReadInsideCatchAll(bad); }),
        "a load fault inside try/catch (...) in a noexcept callee is caught");

    char buffer[16]{};
    Expect(!RuffnecKk::SehCall([&] { CopyNoexcept(buffer, reinterpret_cast<const void*>(BadPointer()), sizeof(buffer)); }),
        "a fault in memcpy from a noexcept callee is caught");

    const NativeFn native = WriteThroughPointer;
    Expect(!RuffnecKk::SehCall([&] { native(reinterpret_cast<void*>(BadPointer())); }),
        "a write fault in a function called through a pointer is caught");

    bool inner = true;
    Expect(RuffnecKk::SehCall([&] { inner = RuffnecKk::SehCall([&] { value = *bad; }); }) && !inner,
        "a nested guard catches its own fault and the outer one completes");

    int caught{};
    for (int i = 0; i < 1000; ++i) caught += RuffnecKk::SehCall([&] { value = *bad; }) ? 0 : 1;
    Expect(caught == 1000, "the guard stays usable after repeated faults");

    const std::int32_t good = 5;
    Expect(RuffnecKk::SehCall([&] { value = ReadNoexceptCalling(&good); }) && value == 6, "a readable address still reads");

    std::printf("%s (%d failures)\n", Failures == 0 ? "PASS" : "FAILED", Failures);
    return Failures == 0 ? 0 : 1;
}
