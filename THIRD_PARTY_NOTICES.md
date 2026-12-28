# Third-Party Notices

This file records third-party software, documentation, and prior work used by
the RuffnecKk D2RLoader Suite. It does not replace or broaden any upstream
license or permission. The repository `LICENSE` applies only where RuffnecKk
has the right to apply it.

## D2RLoader PluginSDK v3

The Suite targets and vendors the minimal build surface of the
[D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK):

- tag: `v3`;
- commit: `4933e2c42cb2592958cd0df3b6dc5003102252d1`;
- upstream commit date: 2026-08-11;
- license: MIT, copyright 2026 D2RLoader contributors;
- retained paths: `third_party/PluginSDK/include/D2RLPlugin/`,
  `third_party/PluginSDK/cmake/`, and `third_party/PluginSDK/LICENSE`.

The retained upstream files and their SHA-256 values are listed in
`third_party/PluginSDK/UPSTREAM-SHA256.txt`. The adjacent `CMakeLists.txt` is a
RuffnecKk integration adapter, not an upstream PluginSDK file. Suite DLLs built
against this pin use the PluginSDK ABI; the complete MIT text is retained at
`third_party/PluginSDK/LICENSE`.

## D2RLoader PluginSDK v4

Vendor Stock Refresh 2.0.0 and Extended Act Level IDs 1.0.0 use the separately
pinned v4 header surface from the official
[D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK):

- tag: `v4`;
- commit: `6eb8f8b6192868214706bd6d528c5294f2f551b7`;
- upstream commit date: 2026-08-30;
- license: MIT, copyright 2026 D2RLoader contributors;
- retained paths: `third_party/PluginSDK-v4/include/D2RLPlugin/` and
  `third_party/PluginSDK-v4/LICENSE`.

The retained upstream files and their SHA-256 values are listed in
`third_party/PluginSDK-v4/UPSTREAM-SHA256.txt`. The adjacent `CMakeLists.txt`
is a RuffnecKk integration adapter. Components that do not require a v4-only
service remain built against the v3 pin above.

## D2RLoader PluginSDK v0.5.0

Instant Mercenary Auras uses the plugin ABI 5 header surface promoted with D2RLoader 1.4.1,
from the official [D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK):

- tag: `v0.5.0`;
- commit: `8d6bf3633554800f0f870d9ae84fc1935ce223a3`;
- upstream commit date: 2026-12-06;
- license: MIT, copyright 2026 D2RLoader contributors;
- retained paths: `third_party/PluginSDK-v5/include/D2RLPlugin/` and
  `third_party/PluginSDK-v5/LICENSE`.

The retained upstream files and their SHA-256 values are listed in
`third_party/PluginSDK-v5/UPSTREAM-SHA256.txt`. The adjacent `CMakeLists.txt`
is a RuffnecKk integration adapter.

## D2RLoader PluginSDK v0.6.0

MapSense 2.3.1 uses the header surface promoted with D2RLoader 1.4.2 (plugin
ABI 5), from the official
[D2RLoader PluginSDK](https://github.com/D2RLoader/PluginSDK):

- tag: `v0.6.0`;
- commit: `9345b9508b2448189fc41c97d7c31cbce07a0311`;
- license: MIT, copyright 2026 D2RLoader contributors;
- retained paths: `third_party/PluginSDK-v0.6.0/include/D2RLPlugin/` and
  `third_party/PluginSDK-v0.6.0/LICENSE`.

The retained upstream files and their SHA-256 values are listed in
`third_party/PluginSDK-v0.6.0/UPSTREAM-SHA256.txt`. The adjacent
`CMakeLists.txt` is a RuffnecKk integration adapter.

## D2R Damage Numbers and D2RHUD-2.4 / Floating Damage

The original player-facing project and feature design is
[Fr4nsson/D2RDamageNumbers](https://github.com/Fr4nsson/D2RDamageNumbers),
published under the MIT License, copyright 2026 Fr4nsson. Its complete license
text is retained at `third_party/notices/D2R-DAMAGE-NUMBERS-LICENSE.txt`.

The Suite's direct implementation source is a reduced and adapted derivative of
[locbones/D2RHUD-2.4](https://github.com/locbones/D2RHUD-2.4) at commit
`b9373f8508282948ceb3e2b56f892d9eba475744`.

The derivative is contained in these Suite paths:

- `plugins/floating-damage/src/floating_damage.cpp` and `.hpp`; and
- the D2RHUD-facing integration in `plugins/floating-damage/src/plugin.cpp`.

RuffnecKk changes include drawing, placement and combat capture through the
PluginSDK, TOML configuration, fail-closed validation, Kodia font index 12
support, and removal of bundled mod fonts. The DirectX 12 renderer of the
original is no longer part of it.
The public binary containing this work is
`d2rl-ruffneckk-floating-damage.dll`.

## Dear ImGui 1.91.5

MapSense statically links selected sources from
[Dear ImGui](https://github.com/ocornut/imgui):

- tag: `v1.91.5`;
- commit: `f401021d5a5d56fe2304056c391e78f81c8d4b8f`;
- license: MIT, copyright 2014-2024 Omar Cornut;
- compiled source: core ImGui plus the Win32 and DirectX 12 backends;
- public artifact: `d2rl-ruffneckk-mapsense.dll`.

The complete upstream license text is retained at
`third_party/notices/IMGUI-LICENSE.txt` (SHA-256
`0EBF8FEB061536BDEBD7C6A365B64808AE3479048B1C44113E19037680C5F2BE`).

## MinHook 1.3.4

MapSense statically links
[MinHook](https://github.com/TsudaKageyu/minhook):

- tag: `v1.3.4`;
- commit: `c3fcafdc10146beb5919319d0683e44e3c30d537`;
- license: two-clause BSD;
- copyright: 2009-2017 Tsuda Kageyu, with the bundled HDE32/HDE64 portions
  copyright 2008-2009 Vyacheslav Patkov;
- public artifact: `d2rl-ruffneckk-mapsense.dll`.

The complete upstream license and both HDE notices are retained
at `third_party/notices/MINHOOK-LICENSE.txt` (SHA-256
`2BFFF5FA29FC5D1CB2745ACFAAD9D930E983F5C8DD97E0EC5735D9199CF8F416`).

## toml++ 3.4.0

MapSense, Shared Waypoints, Bulk Skill Point Allocation, Expanded Critical Strike and Quest Shortcuts use the header-only
[toml++](https://github.com/marzer/tomlplusplus) library for configuration parsing:

- tag: `v3.4.0`;
- commit: `30172438cee64926dc41fdd9c11fb3ba5b2ba9de`;
- license: MIT, copyright Mark Gillard;
- public artifacts: `d2rl-ruffneckk-mapsense.dll`, `d2rl-ruffneckk-shared-waypoints.dll`,
  `d2rl-ruffneckk-bulk-skill-point-allocation.dll`, `d2rl-ruffneckk-expanded-critical-strike.dll` and
  `d2rl-ruffneckk-quest-shortcuts.dll`.

The complete upstream license is retained at
`third_party/notices/TOMLPLUSPLUS-LICENSE.txt` (SHA-256
`529BC3900A9571E49DB285B0DF432397E70B881CC3BF48DE6667AE74FF4B06D8`).

## nlohmann/json 3.12.0

Larzuk Sockets vendors the single-header distribution of
[nlohmann/json](https://github.com/nlohmann/json):

- tag: `v3.12.0`;
- tag commit: `55f93686c01528224f448c19128836e7df245f72`;
- retained header: `plugins/larzuk-sockets/third_party/nlohmann/json.hpp`;
- retained header SHA-256:
  `5F09D1EEBE9B3557F21DF155869AF13BCDE79B74A0748F82CA946E8CC088AAA0`;
- primary license: MIT, copyright 2013-2025 Niels Lohmann and contributors;
- public artifacts: `d2rl-ruffneckk-larzuk-sockets.dll` and `d2rl-ruffneckk-shared-waypoints.dll`.

Shared Waypoints uses the same vendored header to read mod metadata.

The header also retains Google Abseil utility code under Apache License 2.0
and Florian Loitsch's Grisu2 implementation under MIT. Complete license texts
are retained beside the header as `LICENSE.MIT` and `LICENSE.APACHE-2.0`.
Bulk Skill Point Allocation reads its settings with toml++ and does not contain
or link nlohmann/json.

## RuffnecKk MapSense provenance

### libd2 map generator

The packaged `RuffnecKkMapSenseMapgen.exe` is based on the clean-room
[jaenster/libd2](https://github.com/jaenster/libd2) project:

- commit: `ac4d735e57fcab6a3c356f810bb256da95a93716`;
- local adaptation: `addons/RuffnecKkMapSense/mapgen/libd2-mapsense.patch`;
- source license: MIT, copyright 2026 jaenster;
- public artifact: `RuffnecKkMapSenseMapgen.exe`.

The complete upstream notice is retained at
`third_party/notices/LIBD2-LICENSE.txt` (SHA-256
`4785073757DDB0D3DF5E05A7AAB9B67A3FFB69F2E0E459A7D4C66DCFD7FB0C92`).
That notice applies the MIT license to libd2's clean-room Zig source, but
explicitly excludes its Diablo-derived binary blobs and map fixtures. Provenance and redistribution rights for
every derived public payload remain a separate release gate.



### MapSense Fork: mingw-w64 build runtime

The MapSense Fork DLL built from Linux (`plugins/mapsense/scripts/build-mingw.sh`,
clang for `x86_64-w64-mingw32`) links these runtime pieces statically. An MSVC
build of the same source does not contain them.

- mingw-w64 CRT startup code and winpthreads (mingw-w64 14.0.0): the MinGW-w64
  runtime licence (MIT/ZPL-style; some files public domain). The notices it
  requires for binary distribution are retained at
  `third_party/notices/MINGW-W64-RUNTIME-LICENSE.txt` (SHA-256
  `1DB8DA07B436C68833C0673FFEE3D9FCB2526047F3820B81661865DFEDC79A1F`) and
  `third_party/notices/MINGW-W64-LICENSE.txt` (SHA-256
  `F38E6194BD3BFA1B654F118E5ACEFE0AEAD437BBE669EEE43957CCC65A7127F1`).
- libstdc++ and libgcc (GCC 16.2): GPL-3.0 with the GCC Runtime Library
  Exception 3.1. The DLL is compiled by clang, a compilation process not based
  on GCC, so the exception applies and imposes no conditions on the DLL.
- `common/src/seh_call.c` is RuffnecKk Suite / MapSense Fork code, MIT.

### Semantic references

MapSense consulted D2MOO at commit
`19019806df7f3e877fa105b05395d1e3597e2316` for historical Diablo II behavior
and D2RMH at commit `32d55b8ab9a3e9b380103e73e3c8d328cd4f3ad4`
for the semantics of intersecting collision openings. It copies no source,
address, 32-bit ABI, structure layout, or binary from either project. All D2R
native evidence is independently governed against the current 64-bit runtime.

## eezstreet/d2rdoc

[eezstreet/d2rdoc](https://github.com/eezstreet/d2rdoc) is the primary
documentation reference used for current Diablo II: Resurrected data tables
and TXT headers.

- consulted revision: `7a0fbf622b3fc94be642b5cffbe26df50e4bd668`;
## D2MOO

[D2MOO](https://github.com/ThePhrozenKeep/D2MOO) and its contributors provided
semantic reference material for historical Diablo II engine behavior. The
workspace reference is pinned to commit
`19019806df7f3e877fa105b05395d1e3597e2316`.

The governed missions and retained source documentation currently confirm
D2MOO consultation for these Suite components:

- Item Durability;
- Unified Ethereal Item Rules;
- Repair Costs Cap;
- Vendor Stock Refresh;
- Potion Auto Pick Up;
- Mass Identify;
- Cube Quick Move;
- Prevent Merc Death in Town;
- Remote Stash;
- Floating Damage;
- Burn Damage Fix;
- MapSense;
- Larzuk Sockets;
- Bulk Skill Point Allocation;
- Expanded Critical Strike;
- Gamble Screen Limit; and
- Quantity Display Fix.

This is a knowledge credit, not native evidence. No D2MOO address, 32-bit ABI,
or legacy structure layout is reused as proof for D2R 3.2.92777. Native RVAs,
signatures, callbacks, structure fields, and calling conventions are
independently established against the governed 64-bit game image.

## Memory patch provenance

All Suite memory patch JSON manifests are RuffnecKk-authored ports for D2R
3.2.92777. The JSON files contain strict expected bytes and do not contain
third-party program source. `tests/data/compatibility/native-writes-3.2.92777.json` is the
central write index. The table below records the conceptual lineage and the
local governed evidence for every shipped patch feature.

| Suite artifact | Concept and prior source | Governed 92777 evidence / credit |
|---|---|---|
| `ruffneckk-gamble-screen-limit.json` | RuffnecKk Gamble Screen Limit add-on | D2MOO semantic credit |
| `ruffneckk-quantity-display-fix.json` | RuffnecKk Qty Display Issue add-on | D2MOO semantic credit |
## Distribution requirements

- Preserve this notice with public source distributions.
- Reproduce the relevant dependency notices with any binary distribution that
  contains the corresponding dependency or derivative.

- Do not redistribute eezstreet's five PluginPack DLLs as Suite artifacts.
- No Kodia or other mod font is redistributed by Floating Damage. The plugin
  reads `data/hd/ui/fonts/kodia.ttf` from the installed mod as font index 12
  and otherwise falls back to index 0.

## Optional I Hate TOMLs client

The optional settings-menu client in `common/include/RuffnecKk/iht/` derives
from wild-healer/D2R-Tools commit
`8b4e508ea88bcc3c2ab1b1e014a6acd9f3518120`,
`plugins/i-hate-tomls/include/i_hate_tomls_client.h`. Attribution and the
SDK-v3 adaptation history remain in the header. No I Hate TOMLs DLL is bundled.
The permanent plugin-communication contract derives from D2RLoader/PluginSDK
commit `03a5af9e0feb3f95f95e148e330e01f6635950df`; its MIT notice is retained
beside the adapted header as `PluginSDK-LICENSE`. The consumer's ABI remains
PluginSDK API v3, with communication service availability checked at runtime.

## Auto Pickup 3.0.1

Auto Pickup derives from atsay714/D2R-Pickit 0.10.1, commit be89040f742666b6343c25811fc78b16f29ce468, copyright 2026 Andrew Tsay (atsay714), MIT. RuffnecKk added potion belt-column routing and integration changes. Exact MIT and third-party notices remain in plugins/auto-pickup/LICENSE and THIRD_PARTY_NOTICES.md and are embedded in the release DLL.

## Terror Zone Chests 1.0.0

The byte signature of the game's Terror Zone test comes from [d2rAI-toolkit](https://github.com/synpoox/d2rAI-toolkit), MIT, copyright Nugwa628 and contributors. No code of it is included.

## Quest Shortcuts 1.0.0

The signature scanner (`sig.cpp` and `sig.h`) comes from [d2rAI-toolkit](https://github.com/synpoox/d2rAI-toolkit), MIT, copyright 2026 Nugwa628 and contributors. The complete license is retained at `plugins/quest-shortcuts/third_party/d2rai-toolkit/LICENSE`.
