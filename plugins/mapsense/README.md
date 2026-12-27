# RuffnecKk MapSense

An independently versioned RuffnecKk D2RLoader plugin with global or mod-local installation. Preserve existing compatible configuration when updating.

## Public Suite build

This directory is the source for the public MapSense DLL and release configuration.
The private Hoardling customization lives as a patch in the Diablo workspace
under `plugin-dev/mapsense/reimagined-local/` and has its own build output.
The Suite packager checks the public plugin identity before accepting its DLL.

## Reimagined 3.1.1 R27

MapSense recognizes the exact Maps stat reader and Pyre automap callback shipped
in the [public Reimagined 3.1.1 R27 archive](https://github.com/D2R-Reimagined/d2r-reimagined-mod/releases/tag/3.1.1).
The existing hook ownership and trampoline checks still apply. To run the two
offline compatibility tests, set `RUFFNECKK_MAPSENSE_REIMAGINED_R27_PLUGINS`
to the extracted archive's `mods/Reimagined/d2rloader/plugins` directory.

## Offline map seeds

MapSense includes MadMike's Map Seed Selector. Disable the standalone
`d2rl-map-seed-selector.dll` when using the integrated picker. Keep the existing
`map-seed-selector.toml` beside `ruffneckk-mapsense.toml` in the active config
scope to retain saved seeds, the selected seed and UI placement. MapSense
creates a seedless config if the file is missing.

Choose a saved seed or add a decimal or hexadecimal seed on the Offline
character selection screen. **Off** uses the game's character map behavior.
Keep D2RLoader's **Generate new map layouts** disabled for static seeds.
The picker is gated to the Offline route. MapSense builds its atlas from the
active game's seed.

The picker is based on [Map Seed Selector v0.1.54](https://github.com/MadMike616/d2rl-map-seed-selector/tree/68b0802d0f7e6e1cd782d2874dfce25272fa9b98)
and retains [MadMike's MIT license](src/seed_selector/LICENSE).

## Reimagined 3.1.1 bundle r15

Version 2.2.6 also admits the exact bundle-r15 Maps 0.12.5 reader through a complete additional profile. Earlier supported profiles, independent Core/ownership checks and existing features remain intact. Offline qualification is distinct from startup, gameplay, saves and multiplayer.

## Eastern Sun Resurrected compatibility (2.2.7)

Supports the exact CelestialRayOne Loot Filter 1.5.3 automap callback while
preserving its return value, plus the directly installed Max Life One 1.0.2
stat-reader hook. Complete code and ownership checks remain mandatory. The
existing Pyre and Reimagined Maps profiles remain available.

The map-generation companion now leaves preset levels without a matching
LvlPrest definition empty instead of crashing generation of the whole act.
This fixes the ESR Act V reveal crash caused by its undefined level 137.
Update the helper executable together with the DLL and preserve existing settings.

ESR tester confirmation covers navigation, monster markers and the reveal fix.
Offline fixtures cover both loot filters separately and damaged-hook rejection;
loading both filters together, persistence and multiplayer are not qualified.

## Reimagined Bundle 16 compatibility

Version 2.2.8 admits the exact Reimagined 3.1.1 Bundle 16 Maps provider while retaining all earlier supported profiles and fail-closed checks. Also supports Pyre Loot Filter revision 5 without replacing the native hook; retains the ESR and Act V fixes from 2.2.7. Private merged-installation startup evidence does not qualify these newly versioned Hub artifacts for gameplay, persistence or multiplayer.

Version 2.4.1 draws the labels of maps that have no automap cells, asks the map helper once more when a label request times out, stops calling the arrival spot of an endgame map a waypoint, and drops colour codes from boss names.

Version 2.4.0 adds Drop Markers: a chat line, a pop-up and a light beam for the runes, misc items, uniques and set items you choose. Turn on Enable Drop Markers in the menu, or set `[drops] enabled = true`; it is off by default. A settings file from an earlier pd2rX build (schema 22) keeps it on. This version also works beside PD2R's loot filter on D2RLoader 1.4.2.

Version 2.5.0 draws through D2RLoader instead of its own DirectX 12 hooks, and reads units, stats, items, quests, tables, automap positions, open panels and the seed dropdown art through D2RLoader services. It looks up 65 places in the game's code instead of 129. It no longer looks for Floating Damage at startup, and the draw interface that other plugins could use is gone. MapSense and Floating Damage 2.0 each draw for themselves, so they work together or alone, under any file name.

Version 2.5.1 shows coloured item names in Drop Markers without the digit of their colour code, and draws the pop-up and the menu in the Exocet font of the map labels. Keys typed in a MapSense text box stay out of the game, and Escape closes the menu. The map seed picker follows the game's language.

Version 2.6.0 shows the game's own item tooltip on ground items when the native tooltip code is recognized, and the plain text box otherwise. The tooltip shows while Ctrl is held, with the mouse on the item or on its label; the plain box covers labels only. Drop Markers gain a Map Marker tick per item, stored in `[drops.marker]`, and a shape, color and size per kind of item, stored in `[drops.marker_style.rune]`, `.misc`, `.unique` and `.set`. Map symbols are cut out where an item label or tooltip is on screen. A settings file saved by 2.6.0 is rejected by 2.5.1 and older.
