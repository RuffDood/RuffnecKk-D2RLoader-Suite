# MapSense (Drop Markers, Light Beams, Pop-up Text, Pyre 1.4.0+rev.0 profile, PD2R loot-filter bridge)

Replaces the MapSense 2.3.0 Hub download that pd2rX pins today. pd2rX installs all four files below.

- Ticket: BRODIABLO/Diablo#1173, merged as Diablo PR #1271 (merge commit `de17ea6237a108211c297a6599f721b109841a4c`).
  The build also carries #1161 (Pyre 1.4.0+rev.0 profile), #1170 (Drop Markers) and the Light Beams and Pop-up Text columns.
- PD2R loot-filter bridge (BRODIABLO/Diablo#1162): MapSense attaches to the original-call slot of PD2R's `loot-filter.dll`
  (plugin id `loot-filter`) instead of refusing its marker hook when the loot filter owns the automap hook.
- DLL source: `plugin-dev/mapsense/experiments/1170-rune-chat/` in `BRODIABLO/Diablo` at
  `de17ea6237a108211c297a6599f721b109841a4c`. It is a full MapSense plugin tree on Suite base `17952ee0b2c2e290fa579d6dfab6b54791de45bb`
  (`SUITE-BASE.txt`). On top of it, `src/automap_hook_bridge.cpp`, `src/automap_hook_bridge.hpp`,
  `src/pd2r_loot_filter_automap_witness.hpp` and `src/pd2r_loot_filter_bridge_tests.cpp` are this repository's
  `plugins/mapsense/src/` files at the commit that adds the bridge (the two bridge files were identical in both trees
  before it), and `CMakeLists.txt` gains the same `mapsense_pd2r_loot_filter_bridge_tests` target.
- DLL build: exported tree at `<export>/plugins/mapsense` with `common`, `third_party` and `tools` beside it; Visual Studio 2022
  generator, x64, MSVC 19.44; imgui, MinHook, nlohmann_json and toml++ taken from FetchContent checkouts
  (`FETCHCONTENT_SOURCE_DIR_*`), `RUFFNECKK_SUITE_WARNINGS_AS_ERRORS=OFF`:

```
cmake -S <export>/plugins/mapsense -B <build> -G "Visual Studio 17 2022" -A x64
cmake --build <build> --config Release --target ruffneckk_mapsense
```

  Build folder: `plugin-dev/mapsense/builds/1162-pd2r-loot-filter-bridge/` (`candidates/d2rl-ruffneckk-mapsense.dll`),
  clean configure with `BUILD_TESTING=ON`. `ctest`: 27/28; the PD2R loot-filter bridge (against pd2rX's `loot-filter.dll`,
  sha256 `b0208fe69084a9c4754620413737b2f0e85d76b65d0c72af05575b7c5aba838b`) and Celestial 1.8.2 bridge tests pass.
  `ruffneckk.mapsense.policy` fails at `input.is_open()` (a missing input file), the same on the tree without the bridge.
- Live check: Diablo run `plugin-dev/compatibility-check/testing/runs/20261216-1173-items-r3` and `-r4` (previous DLL); the
  bridge build's live check is part of BRODIABLO/Diablo#1162 (pd2rX PR 136).
- Mapgen helper: the 2.3.0 helper, unchanged. The `mapgen/` source of this build is identical (line endings aside) to Suite
  `c0aba69977a9e848141004ab6ba604aeb5fd4fca`, and the exe is the one inside `RuffnecKk-mapsense-v2.3.0.zip`
  (zip sha256 `a9945c923312f466f812928cc3958e64f7ce2a7c60b88c8a54b27a3fd3908e2c`), built with Zig from `plugins/mapsense/mapgen`.
- Config: `ruffneckk-mapsense.toml`, the candidate that sits beside the build (new installs only; players keep their own).
- License: MapSense is MIT (`/LICENSE` at the repository root). The Mapgen helper embeds Map-Seed-Selector code, MIT, copyright
  MadMike (`MapSense-Map-Seed-Selector-MIT.txt`); it must travel with the exe. pd2rX installs it as
  `d2rloader/licenses/mapsense/Map-Seed-Selector-MIT.txt`.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-mapsense.dll` | `f25a62206060737d66ebe18bce7b74c2a37f8795cb47144962b8e741377e5240` |
| `RuffnecKkMapSenseMapgen.exe` | `045d3edf6b8c3bf0da65c93815f711bb7ca2db973836bbaa949ee50e630bc0b4` |
| `ruffneckk-mapsense.toml` | `bdb3794aa38853b23815730dc389b77b8085f91e36232d4520c2aa200db7293d` |
| `MapSense-Map-Seed-Selector-MIT.txt` | `0293309f6b5d3626ec313c7edbffa7853461eda399efd27f751f08ef01be6cda` |
