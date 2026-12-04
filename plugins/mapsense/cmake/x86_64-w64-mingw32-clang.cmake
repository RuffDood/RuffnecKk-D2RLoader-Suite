# Cross-build MapSense for 64-bit Windows from Linux with clang + lld (mingw-w64 headers and
# runtime), llvm-ml for the MASM file and binutils windres for resources. Used by
# scripts/build-mingw.sh; upstream's MSVC build does not use this file.
#
#   cmake -S plugins/mapsense -B build/mingw \
#         -DCMAKE_TOOLCHAIN_FILE=plugins/mapsense/cmake/x86_64-w64-mingw32-clang.cmake
#
# Tested with clang/lld/llvm-ml 23.1, mingw-w64 14 (gcc 16.2 libstdc++), binutils 2.47.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)

set(RUFFNECKK_MINGW_TRIPLE x86_64-w64-mingw32)
set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
set(CMAKE_C_COMPILER_TARGET ${RUFFNECKK_MINGW_TRIPLE})
set(CMAKE_CXX_COMPILER_TARGET ${RUFFNECKK_MINGW_TRIPLE})
set(CMAKE_RC_COMPILER ${RUFFNECKK_MINGW_TRIPLE}-windres)
set(CMAKE_ASM_MASM_COMPILER llvm-ml)
set(CMAKE_ASM_MASM_FLAGS_INIT "-m64")

set(CMAKE_FIND_ROOT_PATH /usr/${RUFFNECKK_MINGW_TRIPLE})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

# Self-contained binaries: libstdc++, libgcc and winpthreads are linked statically, so the DLL
# needs no MinGW runtime DLLs beside it (the UCRT comes with Windows and Wine). Reproducible:
# no link time stamp, no build id, symbols stripped.
set(RUFFNECKK_MINGW_LINK_FLAGS
    "-fuse-ld=lld -static -Wl,--no-insert-timestamp -Wl,--build-id=none -s")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${RUFFNECKK_MINGW_LINK_FLAGS}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${RUFFNECKK_MINGW_LINK_FLAGS}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${RUFFNECKK_MINGW_LINK_FLAGS}")

# Static libstdc++ needs winpthreads after it on the link line.
set(RUFFNECKK_MINGW_STANDARD_LIBRARIES
    "-lkernel32 -luser32 -lgdi32 -lwinspool -lshell32 -lole32 -loleaut32 -luuid -lcomdlg32 -ladvapi32 -Wl,-Bstatic -lwinpthread")
set(CMAKE_C_STANDARD_LIBRARIES "${RUFFNECKK_MINGW_STANDARD_LIBRARIES}")
set(CMAKE_CXX_STANDARD_LIBRARIES "${RUFFNECKK_MINGW_STANDARD_LIBRARIES}")

# Run test executables under wine (ctest).
find_program(RUFFNECKK_WINE wine)
if(RUFFNECKK_WINE)
    set(CMAKE_CROSSCOMPILING_EMULATOR "${RUFFNECKK_WINE}")
endif()
