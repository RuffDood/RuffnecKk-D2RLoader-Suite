# Cast Triggers 1.3.1 (D2RLoader 1.4.2)

- Change: item casts run the skill's `ItemEffect` function again. 1.3.0 cleared the game's item-effect argument for every
  item cast, to start the skill's missile on the caster. That also made Nova, Frost Nova and Chain Lightning from items
  run their ordinary function. 1.3.1 changes only the missile start (`0x43AF86`), so a
  skill's own missile still starts on the wearer. Item novas now ring the target, and Chain Lightning's first bolt
  starts there.
- Known limits:
  - On 1.4.2, its hook on the skill handler (`0x43ACB0`) keeps the loader's skill-do event (`registerSkillDoListener`)
    from other plugins.
  - On 1.4.2, the on-kill extension and the critical strike, Crushing Blow and Open Wounds triggers are off; a
    configured one logs a warning. pd2rX uses none of them.
  - Procs that Cast Triggers itself casts (on cast, on block, while channeling) still run the ordinary function.
- Source: `plugin-dev/cast-triggers/experiments/item-effect-cell-20261224/cast-triggers/` in `BRODIABLO/Diablo` at
  `4c971b6fb178530206f0fc419f43ab7c372dab43` (BRODIABLO/Diablo#1644). The README beside it explains the change over
  1.3.0 (`loader-142-20261222`). It is complete source, with no patches to apply. Export it with LF line endings.
- SDK: D2RLoader PluginSDK tag `v0.6.0`, commit `9345b9508b2448189fc41c97d7c31cbce07a0311`, plugin ABI 5.
  toml++ `v3.4.0` is fetched by CMake.
- Build command (Visual Studio 2022, Release x64):

```
cmake -S cast-triggers -B <build> -A x64 -DD2RL_SDK_DIR=<PluginSDK v0.6.0> -DCAST_TRIGGERS_TESTS=ON
cmake --build <build> --config Release
ctest --test-dir <build> -C Release
```

- Host tests: 9/9 pass. A second build from a fresh export of that commit gave the same DLL, byte for byte.
- Game checks with pd2rX on D2RLoader 1.4.2: 36 Nova and Frost Nova item casts ran pd2rX's item nova 36 times, and 6
  Chain Lightning casts ran the item function 6 times. Cast, block and channel procs fired, and the loader's own proc
  event counted the same number. 1.3.1 was not run on D2RLoader 1.4.1.
- The config, `LICENSE` and `THIRD_PARTY_NOTICES.md` are unchanged from 1.3.0.
- License: MIT, copyright RuffnecKk and contributors (`LICENSE`). `THIRD_PARTY_NOTICES.md` (Celestial's Cast on Cast
  adaptation, toml++) must travel with the DLL.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-cast-triggers.dll` | `baa92ca2135a63160383c8f74a39cadf47506bcc96d9818196765138436e5fb0` |
| `ruffneckk-cast-triggers.toml` | `0e355db8bee1a00825453e95cdadc31bef6f04eef1febac8c967418aeed682c5` |
| `LICENSE` | `e9472fe982609a6d6d79f01dd17d895649303445506a8843f1c79969a939321f` |
| `THIRD_PARTY_NOTICES.md` | `7d2869e325651043b4e73470833a18469841d14d8240b46b549f0745a32b38b3` |
