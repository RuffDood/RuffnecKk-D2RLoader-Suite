# Auto Pickup 3.0.2+v142.1

- Only the source is here. pd2rX carries the DLL itself, in `plugin/auto-pickup/` of `BRODIABLO/pd2rX`
  (BRODIABLO/pd2rX#180).
- Source: this repository at `b416411930f985af4d69b2ed7edb1b2a21b9ccd8` (`CMakeLists.txt common third_party
  plugins/auto-pickup`) plus these patches, in order:
  1. `1-pd2rx-340.patch` (`-p4`, BRODIABLO/Diablo#1127): client commands and stats go through the loader's services;
     accepts pd2rX's flat carried-gold cap.
  2. `2-auto-interact-relays.patch` (`-p3`, BRODIABLO/Diablo#1202): Auto Interact on D2RLoader 1.4.1, next to pd2rX's
     own hooks.
  3. `3-interact-while-moving.patch` (`-p3`, BRODIABLO/Diablo#1387): opens objects while walking.
  4. `4-loader-142-services.patch` (`-p3`, BRODIABLO/Diablo#1402): D2RLoader 1.4.2. The gold limit, the reach check
     and object opening go through the loader's services, and no D2RCore address or bytes are pinned.
- Why not in `plugins/auto-pickup`: the patches would change the plugin for people who do not play pd2rX. On D2RLoader
  1.3.x, gold pickup and locked chests would turn off. The `NativeStatCompat` reader would go too, with the Reimagined
  Maps profiles, including the 0.12.7-r17 one added in `a88e7c0`, after the base commit.
- SDK: the D2RLoader PluginSDK v3 in the export's `third_party/PluginSDK`; the newer services are declared in the
  plugin's source.
- Build commands (Git Bash, Visual Studio 2022, Release x64). `<export>` must be outside any Git repository: inside
  one, `git apply` can skip every file and still exit 0. Keep LF line endings: the DLL embeds its license and notices,
  so a CRLF export gives another hash.

```
git -c core.autocrlf=false -c core.eol=lf archive b416411 CMakeLists.txt common third_party plugins/auto-pickup | tar x -C <export>
cd <export>/plugins/auto-pickup
git -c core.autocrlf=false apply -p4 <patches>/1-pd2rx-340.patch
git -c core.autocrlf=false apply -p3 <patches>/2-auto-interact-relays.patch
git -c core.autocrlf=false apply -p3 <patches>/3-interact-while-moving.patch
git -c core.autocrlf=false apply -p3 <patches>/4-loader-142-services.patch
cmake -S . -B <build> -A x64
cmake --build <build> --config Release
ctest --test-dir <build> -C Release
```

- CTest: 29 of 29 pass. These commands give pd2rX's DLL byte for byte: `d2rl-ruffneckk-auto-pickup.dll`, 451,584
  bytes, sha256 `30b8647cb22d5c74ece3d001334637023e53f0f7a029ee5c3eaf1a35d8c8b57f`.
- License: MIT. The patched source's `LICENSE` and `THIRD_PARTY_NOTICES.md` must travel with the DLL. Upstream:
  atsay714/D2R-Pickit 0.10.1 (MIT).

| File | sha256 |
| --- | --- |
| `1-pd2rx-340.patch` | `b6b222ab590bb655db1f1e4bc3078bca1b6e24172ba80961c9557e90a99d6628` |
| `2-auto-interact-relays.patch` | `85bc833672f53a4b6b2d5bccaa705e34206ee87819311760eae9212b432563c3` |
| `3-interact-while-moving.patch` | `fb6fcaa95d4cd0740aef4db671e9d6a3536a4da447d4a751972f4b309be7825d` |
| `4-loader-142-services.patch` | `09067b0207eeea7d0127870fc499d8e283f99c7a7da1db34c9e8caf47cb83dee` |
