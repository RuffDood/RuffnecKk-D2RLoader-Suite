# Progressive Affixes 0.3.6 (D2RLoader 1.4.2)

- Change: D2RLoader 1.4.2 adds a plugin's default settings to a config file that lacks them. It added the
  simple-format defaults to pd2rX's advanced-format file, and 0.3.5 refused the mixed file.
  - A file with both formats loads. The advanced tables win, and a warning names the ignored tables.
  - An advanced file with the older `[plugin] diagnostics` key and an added `[diagnostics]` table loads too. The
    `[plugin]` key wins, with a warning.
  - The default config is no longer embedded for the loader to add. The plugin creates a missing file and never
    changes an existing one.
- Source: `plugins/progressive-affixes` in this repository, at the commit that added this file.
- SDK: `third_party/PluginSDK-v5` (PluginSDK v0.5.0, plugin ABI 5). It needs D2RLoader 1.4 or later.
- Build command (Visual Studio 2022, Release x64), from the repository root:

```
cmake -S . -B <build> -G "Visual Studio 17 2022" -A x64
cmake --build <build> --config Release --target ruffneckk_progressive_affixes ruffneckk_progressive_affixes_tests
ctest --test-dir <build> -C Release -R progressive-affixes
```

- Two builds, one from a checkout and one from a fresh `git archive`, gave the same DLL byte for byte.
- Game check with pd2rX on D2RLoader 1.4.2, with this DLL: pd2rX's own config loaded with no warning and stayed
  unchanged. A mixed file with the older `diagnostics` key loaded with both warnings, and 10 rare rings at item level
  99 had 6 affixes each. The larger affix sample was taken with an earlier 0.3.6 build.
- The TOML is the plugin's default config. pd2rX ships its own in `companions/config/`.
- License: MIT (`/LICENSE` at the repository root, `/THIRD_PARTY_NOTICES.md` for third parties).

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-progressive-affixes.dll` | `b0b8a2ad1d3418939d3806fec61628bc27c9bfe5fcf7e04553da1567a40754d6` |
| `ruffneckk-progressive-affixes.toml` | `9f4b2678ce5defb2e18256026d45435dd15aaaca4a906985a121fab18f33e679` |
