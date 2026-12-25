# MapSense 2.4.1 (D2RLoader 1.4.2)

pd2rX installs all four files below.

- **Source: this repository's `plugins/mapsense`.** It is the only MapSense source. Earlier builds here came from a copy in
  BRODIABLO/Diablo that had Drop Markers when this repository did not.
- Build, from the repository root, Visual Studio 2022, x64:

```
cmake -S plugins/mapsense -B build/mapsense -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON
cmake --build build/mapsense --config Release
ctest --test-dir build/mapsense -C Release
```

  `ctest`: 27/27, with `RUFFNECKK_MAPSENSE_PD2R_LOOT_FILTER_TEST_DLL` set to the reference `loot-filter.dll` named in
  `src/pd2r_loot_filter_automap_witness.hpp` (26 without it). A build from another folder gives another hash, because MSVC
  hashes source paths. This file is the checked build, copied byte for byte.
- Mapgen helper: built with Zig 0.16.0 from `plugins/mapsense/mapgen` in this repository
  (`plugins/mapsense/scripts/build-helper.sh`: libd2 `ac4d735e57fcab6a3c356f810bb256da95a93716` with
  `libd2-mapsense.patch`, ReleaseSafe, `--seed 0`). Clean builds give the same bytes. It builds only the levels a
  request needs, so pd2rX's extra Act 5 levels no longer stop it. It cuts each level with the size of the game's
  difficulty and labels the red portals next to pd2rX's own portal objects.
- Config: `ruffneckk-mapsense.toml` turns Drop Markers on (`[drops] enabled = true`); the public default is off. It applies to
  new installs. A settings file from an earlier pd2rX build (schema 22) keeps Drop Markers on.
- License: MapSense is MIT (`/LICENSE` at the repository root). The Mapgen helper embeds Map-Seed-Selector code, MIT, copyright
  MadMike (`MapSense-Map-Seed-Selector-MIT.txt`); it must travel with the exe. pd2rX installs it as
  `d2rloader/licenses/mapsense/Map-Seed-Selector-MIT.txt`.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-mapsense.dll` | `a1ca46a6017acea721e60fbebb782d685c1778cef37c0086d8e71be176bca96b` |
| `RuffnecKkMapSenseMapgen.exe` | `a53f240cb9752ddfefabf45d0795440f12e61970314f93b79c3791a346da16c6` |
| `ruffneckk-mapsense.toml` | `11a523883a0e341839d821b9f7b4dd7818f37f3b43ef832506b52aadbe37a60e` |
| `MapSense-Map-Seed-Selector-MIT.txt` | `0293309f6b5d3626ec313c7edbffa7853461eda399efd27f751f08ef01be6cda` |
