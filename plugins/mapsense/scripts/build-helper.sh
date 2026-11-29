#!/usr/bin/env bash
# Builds RuffnecKkMapSenseMapgen.exe (mapgen/) from Linux, as mapgen/build.zig.zon describes:
# libd2 at ac4d735 with libd2-mapsense.patch applied, Zig 0.16.0, ReleaseSafe, --seed 0.
# The build is reproducible: clean builds give the same bytes.
#
#   ZIG=~/.local/opt/zig-0.16.0/zig scripts/build-helper.sh [--build-dir DIR] [--libd2 DIR]
#
#   --build-dir DIR  work folder (default: <repo>/build/mapgen); deleted first (clean build)
#   --libd2 DIR      an existing checkout of github.com/jaenster/libd2 to take commit ac4d735 from
#                    (default: fetch that commit from GitHub)
#
# Prints the sha256 of DIR/zig-out/bin/RuffnecKkMapSenseMapgen.exe.
set -euo pipefail

libd2_commit=ac4d735e57fcab6a3c356f810bb256da95a93716
here="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
repo="$(cd "$here/../.." && pwd)"
build="$repo/build/mapgen"
libd2=""
zig="${ZIG:-zig}"
while [[ $# -gt 0 ]]; do
    case "$1" in
        --build-dir) build="$2"; shift 2 ;;
        --libd2) libd2="$2"; shift 2 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done
if [[ "$("$zig" version)" != "0.16.0" ]]; then
    echo "Zig 0.16.0 is required (set ZIG=/path/to/zig)" >&2
    exit 2
fi

rm -rf "$build"
mkdir -p "$build"
cp -r "$here/mapgen/." "$build/"
mkdir -p "$build/vendor/libd2"
if [[ -z "$libd2" ]]; then
    libd2="$build/libd2-git"
    git init -q "$libd2"
    git -C "$libd2" fetch -q --depth 1 https://github.com/jaenster/libd2.git "$libd2_commit"
    git -C "$libd2" -c advice.detachedHead=false checkout -q FETCH_HEAD
fi
git -C "$libd2" archive --format=tar "$libd2_commit" | tar -x -C "$build/vendor/libd2"
rm -rf "$build/libd2-git"
(cd "$build/vendor/libd2" && git apply --unidiff-zero "$build/libd2-mapsense.patch")

(cd "$build" && "$zig" build -Doptimize=ReleaseSafe --seed 0 \
    --cache-dir "$build/.zig-cache" --global-cache-dir "$build/.zig-global-cache")
sha256sum "$build/zig-out/bin/RuffnecKkMapSenseMapgen.exe"
