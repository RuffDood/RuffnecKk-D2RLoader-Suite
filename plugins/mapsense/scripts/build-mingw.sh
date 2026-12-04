#!/usr/bin/env bash
# Builds the MapSense DLL from Linux with clang + mingw-w64 (cmake/x86_64-w64-mingw32-clang.cmake).
# The output is reproducible: two clean builds of the same source give the same bytes.
#
#   scripts/build-mingw.sh [--build-dir DIR] [--tests] [--release DIR] [--helper EXE]
#
#   --build-dir DIR  build folder (default: <repo>/build/mingw); it is deleted first (clean build)
#   --tests          also build the unit tests and run them under wine (ctest)
#   --release DIR    put an installable plugin folder in DIR: plugins/ (DLL, helper),
#                    config/, licenses/
#   --helper EXE     the RuffnecKkMapSenseMapgen.exe to ship in --release (required with it)
#
# Needs: cmake >= 3.28, make, clang/clang++/lld/llvm-ml (LLVM >= 23), mingw-w64 headers, CRT,
# winpthreads and gcc (for libstdc++), x86_64-w64-mingw32-windres; wine for --tests. Configure
# downloads toml++, nlohmann/json, MinHook and Dear ImGui at their pinned tags/commits.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
repo="$(cd "$here/../.." && pwd)"
build="$repo/build/mingw"
tests=OFF
release=""
helper=""
while [[ $# -gt 0 ]]; do
    case "$1" in
        --build-dir) build="$2"; shift 2 ;;
        --tests) tests=ON; shift ;;
        --release) release="$2"; shift 2 ;;
        --helper) helper="$2"; shift 2 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done
if [[ -n "$release" && ! -f "$helper" ]]; then
    echo "--release needs --helper <RuffnecKkMapSenseMapgen.exe>" >&2
    exit 2
fi

rm -rf "$build"
cmake -S "$here" -B "$build" -G "Unix Makefiles" \
    -DCMAKE_TOOLCHAIN_FILE="$here/cmake/x86_64-w64-mingw32-clang.cmake" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING="$tests"
cmake --build "$build" -j "$(nproc)"

dll="$build/d2rl-ruffneckk-mapsense.dll"
if [[ "$tests" == ON ]]; then
    (cd "$build" && WINEDEBUG=-all ctest --output-on-failure -j 4)
fi
sha256sum "$dll"

if [[ -n "$release" ]]; then
    rm -rf "$release"
    mkdir -p "$release/plugins" "$release/config" "$release/licenses"
    cp "$dll" "$release/plugins/"
    cp "$helper" "$release/plugins/RuffnecKkMapSenseMapgen.exe"
    cp "$here/config/ruffneckk-mapsense.toml" "$release/config/"
    cp "$here/src/seed_selector/LICENSE" "$release/licenses/MapSense-Map-Seed-Selector-MIT.txt"
    cp "$repo/LICENSE" "$release/licenses/RuffnecKk-Suite-MIT.txt"
    cp "$repo/THIRD_PARTY_NOTICES.md" "$release/licenses/"
    for notice in IMGUI-LICENSE.txt LIBD2-LICENSE.txt MINHOOK-LICENSE.txt TOMLPLUSPLUS-LICENSE.txt \
            MINGW-W64-LICENSE.txt MINGW-W64-RUNTIME-LICENSE.txt; do
        cp "$repo/third_party/notices/$notice" "$release/licenses/"
    done
    cat > "$release/INSTALL.txt" <<'NOTE'
Install like any MapSense release (same plugin id and DLL name; it replaces the installed one).

- Copy plugins/* over the existing MapSense plugin files.
- Keep your existing config/ruffneckk-mapsense.toml (and map-seed-selector.toml). Do not copy
  this folder's config over it: it is the shipped default, which has reveal_map = true.
  The DLL writes this default only where no configuration exists yet.
- Remove the MapSense Bridge (d2rl-mapsense-bridge.dll): this MapSense does not need it.
NOTE
    (cd "$release" && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
    echo "release folder: $release"
fi
