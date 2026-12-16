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
| `cast-triggers/` | Cast Triggers (Core 1.4.1 port) | 1.2.1 |
| `floating-damage/` | Floating Damage (StatService, pd2rX default) | 1.5.6+v141.1 |
| `ethereal-item-rules/` | Ethereal Item Rules | 1.0.3 |
| `progressive-affixes/` | Progressive Affixes | 0.3.5 |
| `mapsense-automap-sprites/` | MapSense Automap Sprites | fixture file |

MapSense itself (Drop Markers build with the Pyre 1.4.0+rev.0 profile) is not here yet: it waits for
BRODIABLO/Diablo#1173 to merge, then gets its own `mapsense/` folder.
