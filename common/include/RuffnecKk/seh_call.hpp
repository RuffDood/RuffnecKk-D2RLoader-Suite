#pragma once

// Structured exception guard (seh_call.c). Replaces __try/__except(EXCEPTION_EXECUTE_HANDLER) so
// that native-memory guards work in the mingw build as well as with MSVC: clang's mingw target
// compiles __try without catching faults in it.
//
//     if (!RuffnecKk::SehCall([&] { value = *native; })) { /* faulted */ }
//
// The body runs inside the guard; SehCall returns false when a structured exception (an access
// fault, for example) was raised in it. As with the former __try sites, keep bodies leaf-like:
// no objects that need destructors, no C++ throws, results passed out through captures.

#include <type_traits>

extern "C" int RuffnecKkSehCall(void (*callback)(void* context), void* context) noexcept;

namespace RuffnecKk {

template <class Body>
[[nodiscard]] inline auto SehCall(Body&& body) noexcept -> bool {
    using BodyType = std::remove_reference_t<Body>;
    // Deliberately not noexcept: a frame with a noexcept terminate table between the fault and
    // the guard would end the process under the mingw C++ personality.
    void (*const thunk)(void*) = [](void* context) {
        (*static_cast<BodyType*>(context))();
    };
    return RuffnecKkSehCall(thunk, const_cast<void*>(static_cast<const volatile void*>(&body))) != 0;
}

} // namespace RuffnecKk
