# Cast Triggers 1.2.2 (Core 1.4.1 port, accepts a hooked GetServerUnit)

- Change: 1.2.1 plus one check. `GetServerUnit` (`0x48FE80`) may start with a loader hook's jump (E9 rel32 or FF 25
  absolute) if bytes 16 to 31 still match the game's. Calls go through the hook, which runs the game's function. Every
  other witness stays exact. Why: pd2rX bundles 4Spartah's D2R Ragdoll 1.1.0, which hooks that function, and 1.2.1
  refused at the first table load.
- Source: `plugin-dev/cast-triggers/experiments/getserverunit-hooked-20261221/cast-triggers/` in `BRODIABLO/Diablo`
  (its README lists the changes over `core141-provider-20261215`, the 1.2.1 source at `9d0033fbeb079780b8579dadb4abd96dda7aeefd`).
- SDK: d2r-tools submodule pin `717f727a` (PluginSDK).
- Build command (Release x64):

```
cmake -S cast-triggers -B <build> -A x64 -DD2RL_SDK_DIR=<d2r-tools>/third_party/PluginSDK -DCAST_TRIGGERS_TESTS=ON
cmake --build <build> --config Release
ctest --test-dir <build> -C Release
```

- Host tests: 8/8 pass. Built 2026-12-21 as `plugin-dev/cast-triggers/builds/20261221-getserverunit-hooked/`.
- Slot check: pd2rX with `zz-d2r-ragdoll.dll` loaded, Cast Triggers logs "server unit resolver is hooked by another
  plugin" and "active after DataTablesLoaded ... native fingerprint accepted"
  (`plugin-dev/ragdoll-launch/testing/runs/20261221-ragdoll-fix/` in `BRODIABLO/Diablo`).
- The config, `LICENSE` and `THIRD_PARTY_NOTICES.md` are unchanged from 1.2.1.
- License: MIT, copyright RuffnecKk and contributors (`LICENSE`). `THIRD_PARTY_NOTICES.md` (Celestial's Cast on Cast
  adaptation, toml++) must travel with the DLL.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-cast-triggers.dll` | `f48e17164aa4c6b1c731f986a7f6cdfd90fcfb7f2eee56a18cbd51d004e02790` |
| `ruffneckk-cast-triggers.toml` | `0e355db8bee1a00825453e95cdadc31bef6f04eef1febac8c967418aeed682c5` |
| `LICENSE` | `e9472fe982609a6d6d79f01dd17d895649303445506a8843f1c79969a939321f` |
| `THIRD_PARTY_NOTICES.md` | `7d2869e325651043b4e73470833a18469841d14d8240b46b549f0745a32b38b3` |
