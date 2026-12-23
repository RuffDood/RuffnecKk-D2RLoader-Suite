# MapSense 2.4.0 (D2RLoader 1.4.2)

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
- Mapgen helper: the 2.3.0 helper, unchanged. It is the exe inside `RuffnecKk-mapsense-v2.3.0.zip` (zip sha256
  `a9945c923312f466f812928cc3958e64f7ce2a7c60b88c8a54b27a3fd3908e2c`), built with Zig from `plugins/mapsense/mapgen` at
  `c0aba69977a9e848141004ab6ba604aeb5fd4fca`. Later generator changes in this repository are not in it.
- Config: `ruffneckk-mapsense.toml` turns Drop Markers on (`[drops] enabled = true`); the public default is off. It applies to
  new installs. A settings file from an earlier pd2rX build (schema 22) keeps Drop Markers on.
- License: MapSense is MIT (`/LICENSE` at the repository root). The Mapgen helper embeds Map-Seed-Selector code, MIT, copyright
  MadMike (`MapSense-Map-Seed-Selector-MIT.txt`); it must travel with the exe. pd2rX installs it as
  `d2rloader/licenses/mapsense/Map-Seed-Selector-MIT.txt`.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-mapsense.dll` | `0470100579322684d4c4eadf378c68d3726cce872b8f35d44175157fc015c815` |
| `RuffnecKkMapSenseMapgen.exe` | `045d3edf6b8c3bf0da65c93815f711bb7ca2db973836bbaa949ee50e630bc0b4` |
| `ruffneckk-mapsense.toml` | `11a523883a0e341839d821b9f7b4dd7818f37f3b43ef832506b52aadbe37a60e` |
| `MapSense-Map-Seed-Selector-MIT.txt` | `0293309f6b5d3626ec313c7edbffa7853461eda399efd27f751f08ef01be6cda` |
