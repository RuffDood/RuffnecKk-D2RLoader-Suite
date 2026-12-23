# MapSense 2.3.1 (Drop Markers, Light Beams, Pop-up Text, Pyre 1.4.0+rev.0 profile, PD2R loot-filter bridge, stash panel clip; D2RLoader 1.4.2)

Replaces the MapSense 2.3.0 Hub download that pd2rX pins today. pd2rX installs all four files below.

- Ticket: BRODIABLO/Diablo#1436, Diablo PR #1483 at head `f2ca8d43f0984b8030d11b5605196e74d47721f6`.
- DLL source: **the DLL is built from the Diablo tree, not from this repository's `plugins/mapsense`.** The source folder is
  `plugin-dev/mapsense/experiments/loader-142-20261222/mapsense/` in `BRODIABLO/Diablo` at
  `f2ca8d43f0984b8030d11b5605196e74d47721f6`. **This repository's own MapSense source has no Drop Markers.** It gets the
  same D2RLoader 1.4.2 fixes, but building it does not give this DLL.
- Base of that tree: the source of the previous pinned DLL (`6b501a24...`), which is `experiments/1170-rune-chat` at Diablo
  `de17ea6237a108211c297a6599f721b109841a4c` plus the PD2R loot-filter bridge (`fcd110c`) and the stash panel clip
  (`e605df2`) from this repository. Later `1170-rune-chat` work is in neither DLL.
- D2RLoader 1.4.2 fixes: the map-seed picker works again, the unused gold pickup code check is removed, drop names use
  LocalizationService version 2 and are reduced to plain text, and the build uses PluginSDK 0.6.0
  (`9345b9508b2448189fc41c97d7c31cbce07a0311`).
- DLL build, from the Diablo repository root. The script takes `common`, `tools` and the SDK changes from this repository
  at `e605df2158fd699687ead451ce1a6226786654c3`; Visual Studio 2022 generator, x64:

```
powershell -ExecutionPolicy Bypass -File plugin-dev\mapsense\build.ps1 -Source plugin-dev\mapsense\experiments\loader-142-20261222\mapsense -Tests
```

  `ctest`: 26/26. A build from another folder gives another hash, because MSVC hashes source paths. This file is the
  checked build, copied byte for byte.
- Live check: D2RLoader 1.4.2 with pd2rX, Diablo run `plugin-dev/mapsense/testing/runs/20261222-1436-final`. The chosen map
  seed held over two new games, labels showed in German (`deDE`), gold pickup worked, and startup found 130 of 130 game
  code sites. D2RLoader 1.4.1 was not checked with this DLL.
- Mapgen helper: the 2.3.0 helper, unchanged. The `mapgen/` source of this build is identical (line endings aside) to Suite
  `c0aba69977a9e848141004ab6ba604aeb5fd4fca`, and the exe is the one inside `RuffnecKk-mapsense-v2.3.0.zip`
  (zip sha256 `a9945c923312f466f812928cc3958e64f7ce2a7c60b88c8a54b27a3fd3908e2c`), built with Zig from `plugins/mapsense/mapgen`.
- Config: `ruffneckk-mapsense.toml`, the candidate that sits beside the build (new installs only; players keep their own).
- License: MapSense is MIT (`/LICENSE` at the repository root). The Mapgen helper embeds Map-Seed-Selector code, MIT, copyright
  MadMike (`MapSense-Map-Seed-Selector-MIT.txt`); it must travel with the exe. pd2rX installs it as
  `d2rloader/licenses/mapsense/Map-Seed-Selector-MIT.txt`.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-mapsense.dll` | `77965675381c60a2cda8b43b19e8850d43d67982e36a822e97ef00ccd30581d6` |
| `RuffnecKkMapSenseMapgen.exe` | `045d3edf6b8c3bf0da65c93815f711bb7ca2db973836bbaa949ee50e630bc0b4` |
| `ruffneckk-mapsense.toml` | `bdb3794aa38853b23815730dc389b77b8085f91e36232d4520c2aa200db7293d` |
| `MapSense-Map-Seed-Selector-MIT.txt` | `0293309f6b5d3626ec313c7edbffa7853461eda399efd27f751f08ef01be6cda` |
