# Cast Triggers 1.2.1 (Core 1.4.1 port)

- Ticket: BRODIABLO/Diablo#1144, merged as Diablo PR #1224 (merge commit `9d0033fbeb079780b8579dadb4abd96dda7aeefd`).
- Source: `plugin-dev/cast-triggers/experiments/core141-provider-20261215/cast-triggers/` in `BRODIABLO/Diablo`
  at `9d0033fbeb079780b8579dadb4abd96dda7aeefd`. It is synpoox/d2r-tools `plugins/cast-triggers` at `034bbab4`
  (1.2.0) plus the Core 1.4.1 provider port.
- SDK: d2r-tools submodule pin `717f727a` (PluginSDK).
- Build command (Release x64):

```
cmake -S cast-triggers -B <build> -A x64 -DD2RL_SDK_DIR=<d2r-tools>/third_party/PluginSDK -DCAST_TRIGGERS_TESTS=ON
cmake --build <build> --config Release
ctest --test-dir <build> -C Release
```

- Host tests: 8/8 pass. Built 2026-12-15 as `plugin-dev/cast-triggers/builds/20261215-1144-core141/`.
- License: MIT, copyright RuffnecKk and contributors (`LICENSE`). `THIRD_PARTY_NOTICES.md` (Celestial's Cast on Cast
  adaptation, toml++) must travel with the DLL.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-cast-triggers.dll` | `6d3845e50d8b6585139daa7a0289a7590020941ff282cd92803024a06c8bf1f8` |
| `ruffneckk-cast-triggers.toml` | `0e355db8bee1a00825453e95cdadc31bef6f04eef1febac8c967418aeed682c5` |
| `LICENSE` | `e9472fe982609a6d6d79f01dd17d895649303445506a8843f1c79969a939321f` |
| `THIRD_PARTY_NOTICES.md` | `7d2869e325651043b4e73470833a18469841d14d8240b46b549f0745a32b38b3` |
