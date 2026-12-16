# Floating Damage 1.5.6+v141.1

- Ticket: BRODIABLO/Diablo#1126, Diablo PR #1203 (merge commit `822f604dc9f82271c4b61001e31d4858ec98f0ad`).
- Source: this repository at `b416411930f985af4d69b2ed7edb1b2a21b9ccd8` (`CMakeLists.txt common third_party
  plugins/floating-damage scripts tests`, exported with `git archive`) plus `1126-statservice-pd2rx-default.patch`
  (applied with `git apply -p1` at the export root).
- SDK: D2RLoader PluginSDK v3 from the export's `third_party/PluginSDK`; StatService (service 24, ABI 1).
- Build command: Visual Studio 2022 CMake with Ninja, x64 vcvars, Release, `/MD`, `/Brepro` on the linkers,
  `-DRUFFNECKK_SUITE_WARNINGS_AS_ERRORS=ON`, `FETCHCONTENT_SOURCE_DIR_IMGUI` (imgui `f401021d`) and
  `FETCHCONTENT_SOURCE_DIR_MINHOOK` (minhook `c3fcafdc`) at pinned checkouts, in a short ASCII build directory.
  CTest: 7 of 7 pass. Full recipe: `plugin-dev/floating-damage/experiments/1126-pd2rx-340/README.md` in
  `BRODIABLO/Diablo`.
- License: MIT (`/LICENSE` at the repository root). Floating Damage statically links imgui and MinHook and adapts
  D2R Damage Numbers / D2RHUD code; their notices are in `/THIRD_PARTY_NOTICES.md` at the repository root and must
  travel with the DLL.

| File | sha256 |
| --- | --- |
| `d2rl-ruffneckk-floating-damage.dll` | `1d9041fc4aaa5db1d1ddefb10655000b3fe6f0d718f7774ed81a6e8c2e3be8a6` |
| `1126-statservice-pd2rx-default.patch` | `ee4ec5ebe244e80d1231718b33a43cad98ac6fed1ac85922f6bab54f0961a74f` |
