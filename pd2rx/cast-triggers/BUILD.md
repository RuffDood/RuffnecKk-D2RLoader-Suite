# Cast Triggers 1.3.0 (D2RLoader 1.4.1 and 1.4.2)

- Change: 1.2.2 made to work on D2RLoader 1.4.2 as well as 1.4.1, with one DLL. It picks its path from the services
  the loader offers, not from a version number.
  - On-block uses the game's own block code (the damage report `0x451FB0`) on both loaders, because 1.4.2 reports no
    blocked hits. If that code differs on 1.4.2, on-block alone turns off and the log says why.
  - On 1.4.2, trigger stats are filtered through the loader's Combat service, and no D2RCore address is read. 1.4.1
    keeps its path.
  - Proc aim installs after the triggers. If its game code differs, it turns off, the log says why and the triggers
    stay on.
- Known limits:
  - On 1.4.2, its hook on the skill handler (`0x43ACB0`) keeps the loader's skill-do event (`registerSkillDoListener`)
    from other plugins.
  - On 1.4.2, the on-kill extension and the critical strike, Crushing Blow and Open Wounds triggers are off; a
    configured one logs a warning. pd2rX uses none of them.
  - No block against a summon's attack was seen in the game checks.
- Source: `plugin-dev/cast-triggers/experiments/loader-142-20261222/cast-triggers/` in `BRODIABLO/Diablo` at
  `4272faaaded397fca6471f4cfb0f07c5a22e46c5` (BRODIABLO/Diablo#1457). The README beside it lists the changes over 1.2.2
  (`getserverunit-hooked-20261221`). It is complete source, with no patches to apply. Export it with LF line endings.
- SDK: D2RLoader PluginSDK tag `v0.6.0`, commit `9345b9508b2448189fc41c97d7c31cbce07a0311`, plugin ABI 5.
  toml++ `v3.4.0` is fetched by CMake.
- Build command (Visual Studio 2022, Release x64):

```
cmake -S cast-triggers -B <build> -A x64 -DD2RL_SDK_DIR=<PluginSDK v0.6.0> -DCAST_TRIGGERS_TESTS=ON
cmake --build <build> --config Release
ctest --test-dir <build> -C Release
```

- Host tests: 9/9 pass. A second build from a fresh export of that commit gave the same DLL, byte for byte.
- Game checks with pd2rX on D2RLoader 1.4.1 and 1.4.2: cast and block procs fired, and the loader's own proc event
  counted the same number, so none fired twice. Channel procs were seen on 1.4.2 with this DLL, and on 1.4.1 only with
  an earlier 1.3.0 build.
- The config, `LICENSE` and `THIRD_PARTY_NOTICES.md` are unchanged from 1.2.2.
- License: MIT, copyright RuffnecKk and contributors (`LICENSE`). `THIRD_PARTY_NOTICES.md` (Celestial's Cast on Cast
  adaptation, toml++) must travel with the DLL.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-cast-triggers.dll` | `434a4260a400434e78c8c57037664ee463b225a5d01b8b7fb68f2b144acb5751` |
| `ruffneckk-cast-triggers.toml` | `0e355db8bee1a00825453e95cdadc31bef6f04eef1febac8c967418aeed682c5` |
| `LICENSE` | `e9472fe982609a6d6d79f01dd17d895649303445506a8843f1c79969a939321f` |
| `THIRD_PARTY_NOTICES.md` | `7d2869e325651043b4e73470833a18469841d14d8240b46b549f0745a32b38b3` |
