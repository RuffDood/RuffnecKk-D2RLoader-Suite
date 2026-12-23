# pd2rx/

Companion builds that pd2rX (`BRODIABLO/pd2rX`) ships from this repository. pd2rX pins each file by
repository + commit + path + sha256 in its `companions/manifest.json`; nothing here is a Hub or GitHub
release.

Each folder holds the shipped file(s) byte for byte and a `BUILD.md` record: source repository and
commit, build command, sha256 and license notice. `SHA256SUMS` lists every payload file; check it with
`sha256sum -c SHA256SUMS` from this folder. `.gitattributes` (`* -text`) and `.gitignore` keep git from
converting line endings or ignoring binaries, so the committed bytes equal the recorded hashes.

| Folder | Component | Version |
| --- | --- | --- |
| `cast-triggers/` | Cast Triggers (D2RLoader 1.4.1 and 1.4.2) | 1.3.0 |
| `floating-damage/` | Floating Damage (StatService, pd2rX default) | 1.5.6+v141.1 |
| `ethereal-item-rules/` | Ethereal Item Rules | 1.0.3 |
| `progressive-affixes/` | Progressive Affixes (D2RLoader 1.4.2), public build that pd2rX does not pin | 0.3.6 |
| `mapsense/` | MapSense with Drop Markers, Light Beams, Pop-up Text and the Pyre 1.4.0+rev.0 profile, D2RLoader 1.4.2 (DLL, Mapgen helper, config, notice) | 2.3.1, Diablo #1436 build |
| `mapsense-automap-sprites/` | MapSense Automap Sprites | fixture file |
| `auto-pickup/` | Auto Pickup, source patches only: pd2rX carries the DLL itself | 3.0.2+v142.1 |
