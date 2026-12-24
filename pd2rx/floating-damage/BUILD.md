# Floating Damage 2.0.0+v142.1 (D2RLoader 1.4.2)

- **Source: this repository's `plugins/floating-damage`**, in the commit that added this file. The separate patch of 1.5.6 is gone.
- Ticket: BRODIABLO/Diablo#1613, Diablo PRs #1619 and #1633.
- SDK: D2RLoader PluginSDK 0.6.0 (`third_party/PluginSDK-v0.6.0`). It needs D2RLoader 1.4.2 or later.
- Build, from the repository root, Visual Studio 2022, x64:

```
cmake -S plugins/floating-damage -B build/floating-damage -G "Visual Studio 17 2022" -A x64 -DRUFFNECKK_SUITE_WARNINGS_AS_ERRORS=ON
cmake --build build/floating-damage --config Release
ctest --test-dir build/floating-damage -C Release -E binary-policy
```

  `ctest`: 12/12. `binary-policy` runs `scripts/Test-Suite.ps1`, which fails on Bulk Skill Point Allocation and Cast Triggers and
  reports nothing about Floating Damage. Builds from three folders gave this same file.
- License: MIT (`/LICENSE` at the repository root). Floating Damage adapts D2R Damage Numbers / D2RHUD code; the notice is in
  `/THIRD_PARTY_NOTICES.md` at the repository root and must travel with the DLL. It no longer links Dear ImGui or MinHook.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-floating-damage.dll` | `81e3142624354fee28aafeb4e33e9e8fd536e4d73960de0556cee299f50004a4` |
