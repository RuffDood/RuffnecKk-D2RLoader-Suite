/* Structured exception guard used by RuffnecKk::SehCall (seh_call.hpp).
 *
 * MSVC's __try catches access faults in C and C++ alike. clang's x86_64-w64-mingw32 target
 * accepts __try but does not catch a fault in it (it only sees exceptions raised by calls, and a
 * noexcept frame turns those into std::terminate). This file is therefore the only place with
 * __try, and it is always built with asynchronous SEH: by cl on MSVC builds, and by clang for the
 * x86_64-pc-windows-msvc target with -fasync-exceptions on mingw builds. C has the same calling
 * convention and object format on both targets, so the mingw DLL links it directly.
 *
 * No headers: EXCEPTION_EXECUTE_HANDLER is 1. */

typedef void (*RuffnecKkSehCallback)(void* context);

/* Runs callback(context). Returns 1 when it returned, 0 when a structured exception was raised
 * inside it (the same EXCEPTION_EXECUTE_HANDLER filter every former __try site used). */
int RuffnecKkSehCall(RuffnecKkSehCallback callback, void* context) {
    int completed = 0;
    __try {
        callback(context);
        completed = 1;
    } __except (1) {
        completed = 0;
    }
    return completed;
}
