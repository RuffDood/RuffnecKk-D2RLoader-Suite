# Changelog

## Expanded Critical Strike 0.3.0 - Unreleased

- New: the critical chance of your weapon mastery counts for Impale, Sacrifice and Smite, as it does for normal attacks. It rolls first, then Critical Strike, then Deadly Strike. One success still doubles the physical damage once.
- With several masteries that fit your weapon, the highest chance counts, not the sum.
- Settings stay as they were.
- Requires D2RLoader 1.4.2 or later.

## MassID 2.2.6 - Unreleased

- Works on D2RLoader 1.4.2, through PluginSDK 0.6.0. It no longer patches or hooks the game.
- `Shift + Right Click` on a Tome of Identify and the settings file work as before.
- Charges are taken before items are identified. A Tome with fewer charges than items identifies as many as it can and ends at 0.
- The "Shift + Right Click to Mass ID" line now shows only on a Tome in your inventory or Cube.
- Fixed: D2RLoader can now check that the host and guests use the same settings.
- TCP/IP: the host and every guest need the same version of this plugin.
- Requires D2RLoader 1.4.2 or later. Keep your current version on older versions.

## Quest Shortcuts 1.0.0 - 2026-12-27

- New plugin: four campaign quests lose their needless back-and-forth. Meshif sails without Jerhyn, Alkor pays the Golden Bird in one talk, one click breaks the Hellforge once Hephasto is dead, and one click thaws Anya.
- Each shortcut has its own switch.
- In a TCP/IP game the host needs the plugin.
- Requires D2RLoader 1.4.2 or later.

## Automatic Materials Deposit 2.0.0 - Unreleased

- New: the same button or `Shift+D` also deposits your gold. It fills the personal stash first, then the shared tabs in order. Gold that does not fit stays on you. Turn it off with `deposit_gold = false`.
- New since 1.2, from the unreleased 1.3.0: deposits from a carried Horadric Cube (`include_cube_materials`, off by default) and an optional settings page in I Hate TOMLs.
- Built for D2RLoader 1.4.2, through PluginSDK 0.6.0 only.
- The settings file is now `bulk-currency-deposit.toml`. At the first start, the plugin copies your settings from `ruffneckk-bulk-currency-deposit.toml` in the same folder and renames that file to `.toml.old`.
- Requires D2RLoader 1.4.2 or later. Keep 1.2 on older versions.

## Item Durability 2.0.1 - Unreleased

- Fixed: Impale ignored the resistance percentages when D2RLoader refused the plugin's roll. The plugin now makes that roll itself.
- At 100% resistance the loss is prevented without a roll.
- The log names the first refused roll, and the `item-durability` console command counts them.
- Settings stay as they were.

## Expanded Critical Strike 0.2.0 - Unreleased

- New plugin: Impale, Sacrifice and Smite can deal Critical Strike and Deadly Strike damage. One success doubles the physical damage once.
- Each skill has its own switch. `critical_affects_self_damage = false` keeps a critical hit from raising Sacrifice's life cost.
- In a TCP/IP game the host calculates damage, so the host needs the plugin.
- Requires D2RLoader 1.4.2 or later.

## MapSense 2.6.3 - Unreleased

- Fixed: map labels, lines and markers were drawn over the Waypoint panel, the Advanced Stats page and many other open panels.
- MapSense now reads where each open panel is on screen and draws around it, also for panels that other plugins add. With a controller, map drawing hides while a menu covers the screen.
- Fixed: beside an open panel, map labels, lines and markers disappeared well past the panel's edge.
- Between two open panels, map labels, lines and markers now stay visible, as the game's own map does.

## MapSense 2.6.2 - Unreleased

- Fixed: with many Drop Markers ticks saved, the settings file could grow past 64 KB and MapSense no longer loaded. An affected file loads again, with its settings.
- The settings file stays smaller: a Drop Markers tick takes a line only when it differs from its default.

## MapSense 2.6.1 - Unreleased

- Fixed: without a mod, Drop Markers listed only runes. Misc items, uniques and set items are back, also with a mod that does not ship its own item tables.
- Fixed: without a mod, or with a mod that does not ship the font, the menu, labels and pop-ups did not use the game's Exocet font.

## MapSense 2.6.0 - Unreleased

- Ground Item Tooltips show only while Ctrl is held, with the mouse on the item or on its name.
- Ground Item Tooltips show the game's own item tooltip, with its colors, font and icons. The plain text box stays as the fallback, for example in legacy graphics.
- Ground Item Tooltips have their own section in the menu. The saved choice is kept.
- New: Drop Markers can put a marker on the automap while an item lies on the ground. Tick it per item in the Map Marker column; Pul to Zod are ticked from the start.
- Set the marker's shape, color and size separately for runes, other items, unique items and set items. Shapes: X, cross, dot, triangle, diamond, star and hexagon.
- MapSense's map symbols and names no longer cover item labels and item tooltips.
- Known: an item that a loot filter hides keeps its marker, as with Light Beams.
- MapSense 2.5.1 and older reject a settings file saved by 2.6.0. Keep a copy before updating if you may go back.

## MapSense 2.5.1 - Unreleased

- Fixed: Drop Markers showed a digit before item names that a mod colors, such as "8 Ber Rune dropped" on pd2rX.
- Drop Markers pop-ups use the game's Exocet font, like the map labels. Names with letters that Exocet lacks keep the menu's font.
- The MapSense menu uses Exocet too, and is a little wider. Chinese, Japanese and Korean menus keep their font.
- Fixed: typing in a MapSense text box could still trigger the game's hotkeys and open its panels.
- Escape also closes the MapSense menu, so it no longer covers the game's Save and Exit button.
- The map seed picker on the character screen follows the game's language, like the MapSense menu.

## Progressive Affixes 0.4.0 - Unreleased

- Built for D2RLoader 1.4.2. All changes to the game now go through PluginSDK 0.6.0.
- If the game code for the tier reroll is not the expected one, only the reroll turns off. The affix counts keep working.
- New: `[affix_tiers]` makes the higher tiers of an affix more likely for Magic, Rare and Crafted items. After D2R picks an affix, a second roll within the same stat can happen and the better value is kept.
- With `dynamic_reroll_percentage = true` (the default), the chance is higher for low tiers and lower for high ones. This smooths out the reroll chance and dramatically reduces the chance of truly bad items.
- Off by default: set `enabled = true` under `[affix_tiers]` to turn it on.
- Affixes fixed by a recipe and automagic affixes are not rerolled.
- Each `from_level_N` row is `[magic, rare, crafted]` and applies from that item level. 0 keeps the vanilla odds.
- Not tested in game yet: this SDK 0.6.0 version, and the final reroll formula on Magic and Crafted items.
- Requires D2RLoader 1.4.2 or later. Keep 0.3.6 on 1.4.0 and 1.4.1.

## MapSense 2.5.0 - Unreleased

- D2RLoader now draws the map additions and the MapSense menu, and passes on mouse and keyboard input. MapSense no longer hooks DirectX.
- Units, stats, items, quests, game tables, open panels and the size of the picture come from PluginSDK 0.6.0 services. MapSense looks up 65 places in the game's code instead of 129, so a game update can break fewer features.
- Fixed: after Recreate Game, Reveal Map did nothing until you changed level.
- `mapsense status` also writes its lines to the plugin log.
- Works next to Floating Damage 2.0 or alone, under any file name. Removed: the draw interface that other plugins could use.
- Settings and controls stay as they were in 2.4.1.
- Known, as in 2.4.1: no label, line or marker shows in legacy graphics with black bars, or with a panel open on both sides.
- Requires D2RLoader 1.4.2 or later.

## Item Durability 2.0.0 - Unreleased

- Works on D2RLoader 1.4.2. Earlier versions refuse to load there when durability loss or the ethereal maximum is changed.
- New: the two resistance percentages under `[durability_loss]` also cover the Amazon's Impale, which rolls its own durability loss.
- Hits, Impale and the ethereal maximum now go through PluginSDK 0.6.0.
- Each rule now installs on its own. One that cannot is off, with the reason in the log, and the others still run.
- Fixed: the default settings file has a valid multiplayer `match` list.
- The `item-durability` console command also writes its counters to the plugin log.
- Settings stay as they were. Ethereal maximum durability still stops at 255, the highest value the game can save.
- Known: bows and crossbows get durability, but normal shots do not wear them. The game wears a weapon on melee hits.
- Requires D2RLoader 1.4.2 or later. Keep the earlier version on older loaders.

## Bulk Skill Point Allocation 2.0.0 - Unreleased

- Works on D2RLoader 1.4.2. Everything now goes through PluginSDK 0.6.0, without changes to the game's code.
- The controls and `BulkSkillPointAllocation.toml` stay as they were in 1.5.0. A mod can still have its own settings file.
- New: `enabled` under `[refund]` turns refunds off, so the plugin only spends points.
- Removed: the optional Shift confirmation box and its translated text. `confirmShiftAllocation` in an old file is ignored.
- In a TCP/IP game, refunds need 2.0.0 on the host and on the guest, and must be on for both.
- Known: refunding a skill to 0 points also hides its bonus from items until you spend a point there or rejoin the game.
- Requires D2RLoader 1.4.2 or later. Keep 1.5.0 on older versions.

## Remote Stash 3.0.0 - Unreleased

- Works on D2RLoader 1.4.2. 2.4.0 cannot load there.
- New: a controller shortcut. Hold LB and press the left stick to open the stash; B closes it. Change it in the game's Controls menu, under RuffnecKk Suite, or turn it off with `controller_enabled`.
- New: guests in a TCP/IP game can open their stash anywhere too, and move items and gold. The host and the guest both need 3.0.0.
- The stash, the shortcut, the Inventory button and the item and gold commands now go through PluginSDK 0.6.0. Two changes to the game's code are left, instead of about 30.
- New: `keep_open_while_walking`. Set it to false to close the stash when you click the ground.
- Changed: a new shortcut in the settings file or in I Hate TOMLs applies after a restart.
- Limit: if another plugin refuses a gold transfer on purpose, Remote Stash still makes it, also at the chest in town.
- Requires D2RLoader 1.4.2 or later. Keep 2.4.0 on older versions.

## Terror Zone Chests 1.0.0 - Unreleased

- New plugin: in Hell, chests in a terrorized zone, sparkling chests included, use the loot of the best Act 5 chests, so they can drop every rune up to Zod. In the base game, Act 1 chests stop at Vex.
- The odds stay those of the mod you play. Normal and Nightmare chests, quest chests and chests with their own loot table keep their loot.
- No settings. In a TCP/IP game only the host needs it.
- Requires D2RLoader 1.4.2 or later.

## Charm Aura Trigger Fix 1.8.0 - Unreleased

- The plugin is back, for D2RLoader 1.4.2. Suite 1.4.1 had retired it.
- After you die and restart in town, the auras of your charms start again at their own level. A skill that a charm gives stays on its mouse button.
- Everything now goes through PluginSDK 0.6.0. The three hooks and all fixed game addresses are gone.
- Removed: the restart of charm auras at every zone change, and of worn items at the corpse. In tests on 1.4.2 the game kept or restarted those auras by itself.
- Fixed: the default settings file has a valid multiplayer `match` list, so the loader no longer logs a warning.
- Limit: if one item has several auras, the game still runs only one of them.
- Requires D2RLoader 1.4.2 or later.

## Floating Damage 2.0.0+v142.1 - Unreleased

- D2RLoader now draws the numbers and the DPS counter, and tells the plugin where each monster is on the screen. Floating Damage no longer hooks DirectX or reads game code. The numbers look the same.
- Works next to MapSense under any file name, and no longer shares MapSense's drawing.
- Removed: the draw interface that other plugins could use.
- New: a saved edit of the settings file applies in game at once, without a command. If the edit has a mistake, the settings in use stay and the log names the line. `floating-damage reload` still works.
- `floating-damage on` and `off` now save only that one setting. The rest of the file, comments included, stays as it was.
- A font that fails to load for a moment is tried again. `floating-damage reload` also tries again.
- Text is at most 512 px high, the loader's limit.
- Loads on D2RLoader 1.4.2. That loader writes a hit's life itself, so the code that 1.5.6 checked is gone and it refused to start.
- Direct hits, poison, burning and other life drains now come from the loader's combat listeners. Floating Damage no longer hooks or reads the game's combat code, so it works next to Death Recap and next to plugins that hook the game's state check.
- A tick of several effects takes the color of the one that removes the most life. Before, burning always came first.
- When it refuses to start, the log names the reason.
- On pd2rX, its own DPS counter starts off.
- New: Crushing Blow shows the life it removes. With hit combining on, the blow and a normal physical hit share one number. A critical hit, or one that is mostly elemental, keeps its own number. A blow that another plugin applies without the loader's event shows none.
- Damage that a monster takes back from hitting you ("attacker takes damage") shows as a number, after the monster's resistance.
- New: guests in a TCP/IP game see damage numbers, their own and everyone else's. Host and guests need 2.0. Without it on one side the game works as usual and that player sees no numbers. The DPS counter shows the damage of the whole party.
- New: poison, open wounds, burning and other life drains show as one running total beside the monster, instead of a small number for every tick. It has the color of the element that removed the most life, stays for a second at its exact value, and never mixes with the hit numbers.
- New: hits that come very fast, such as the ground fire of Meteor and Blaze, join that total from 12 hits a second of one element on one monster. Criticals and Crushing Blow keep their own numbers.
- Changed: the `[combining]` settings, `show_tick_popups` and `tick_popup_*` included, now apply to hits only. `max_numbers_on_screen` counts hit numbers and running totals apart.
- Changed: `show_tick_popups` is now `false` by default: quick hits still add up in one number, without a small `+` number for each. Set it to `true` to get them back. A file that you edited keeps its value.
- New: open wounds has its own color, `bleed`, a red-orange.
- Changed: `color_by_damage_type` is now `true` by default. A file that you edited keeps its value. A file without this setting gets the new default. On pd2rX, a file that nobody edited is replaced by the new one.
- With colors by type, a physical critical keeps the critical color.
- Two numbers of one monster, such as a physical and a fire hit, no longer cover each other: the second takes the next column.
- Limits: burning on a monster, and reflected cold, fire and lightning damage were not measured in game.
- Requires D2RLoader 1.4.2 or later. Keep 1.5.6 on D2RLoader 1.3.

## Progressive Affixes 0.3.6 - 2026-12-22

- Loads on D2RLoader 1.4.2 with an advanced-format config. That loader adds missing default settings to config files, and 0.3.5 refused the mix, so items rolled D2R's own affix counts.
- In a file with both formats, the advanced `[[...]]` tables are used and a warning names the ignored ones. The ignored tables skip the range, width and total checks.
- A file in either format with `diagnostics` under `[plugin]` and an added `[diagnostics]` table also loads. The `[plugin]` value is used, with a warning.
- Creates its config file when it is missing and never changes an existing one.
- With diagnostics on, the log names the first 256 selections of each quality instead of only the first.
- Requires D2RLoader 1.4 or later (PluginSDK v0.5.0, plugin ABI 5). Keep 0.3.5 on D2RLoader 1.3.

## Instant Mercenary Auras 1.1.1 - 2026-12-20

- New in the Suite. Starts a mercenary's aura as soon as it is hired, resurrected, or enters the game, instead of waiting for its first natural pulse.
- Loads on D2RLoader 1.4.1 with D2R 3.4.95032, built on PluginSDK v0.5.0 (plugin ABI 5). 1.1.0 refused to start there.
- Works next to other plugins that hook pet placement or aura assignment through D2RLoader with a call-through, such as pd2rX's Bind and Summon and Left Click Auras. It reaches pet placement through its two callers instead of hooking that function.
- Accepts the eight calls that D2RLoader 1.4.1 relays into D2RCore, but only when each one leads into D2RCore.
- When it skips a mercenary, the log names the reason (at most eight lines per session).

Checked live on pd2rX with D2RLoader 1.4.1: the aura started at once on an
Act 2 Thorns hire in Hell, on its resurrection, after Save and Exit into Hell
and into Nightmare, and on a Light Ascendant's Sanctuary hire. Multiplayer was
not checked.

## MassID 2.2.5 - 2026-12-17

Thanks to the community contributor who first ported MassID 2.2.4 to D2RLoader
1.4.1 and found the D2R Ragdoll conflict.

- Loads on D2RLoader 1.4.1 with D2R 3.4.95041, built on PluginSDK v0.5.0 (plugin ABI 5).
- Works next to D2R Ragdoll Physics. MassID accepts Ragdoll's tracked call-through hook on the server-unit resolver, and only that owner's.
- Cain's identify command (opcode 0x34) is now wrapped through D2RLoader's NetworkService, because D2RLoader 1.4 dispatches client commands itself. Other plugins can wrap the same command.
- The Tome quantity is read through D2RLoader's StatService. If it can't be read, the request is rejected and logged instead of counting as accepted.
- A refused request is reported to other plugins as rejected, not handled.
- To find the host game and the sending player, MassID reads three D2R.exe functions and three structure offsets, each guarded by its expected bytes.
- Requires D2RLoader 1.4 or later. It drops the D2RLoader 1.3 stat-compatibility profiles; keep 2.2.4 on D2RLoader 1.3.

Checked live on pd2rX with D2RLoader 1.4.1 and D2R Ragdoll 1.1.0: one
Shift + right-click on the Tome identified three magic rings, and the Tome went
from 10 to 7 charges. Cain's own identify, the cube and stash targets, and
multiplayer were not checked on this build.

## PlayerX Scaling Tweaks 1.3.2+v141.1 - 2026-12-15

- Loads on D2RLoader 1.4.1. Earlier versions refused to start there with "stat compatibility admission failed (provider witness mismatch)".
- Requires D2RLoader 1.4 or later: stat reads go through the loader's stat service.
- Keeps a mod's own monster life per player when PlayerX changes the player count. pd2rX's +70% per extra player now stays +70% instead of becoming vanilla's +50%.
- With `show-usage-counters` on, the log adds a `PlayerX check: monster-life` line.

Checked live on pd2rX with D2RLoader 1.4.1, Normal, player floor 2: PlayerX
loaded and Blood Moor monsters got pd2rX's +70% life. Other mods, persistence
and multiplayer remain unqualified on this build.

## MapSense 2.4.1 - Unreleased

- Labels are drawn on maps that have no automap cells. MapSense received them but skipped them, because it still compared them with the level before.
- When the map helper runs out of time for a level's labels, MapSense asks once more instead of leaving the level without labels.
- A level that has no waypoint in Levels.txt no longer shows a waypoint label or line. pd2rX's endgame maps place a waypoint object where the player arrives.
- Boss names are drawn without their colour code.
- The map helper labels every pd2rX map: it uses the level size of the game's difficulty, finds the red portals when a mod adds portal objects, and reads a large map once.

## MapSense 2.4.0 - Unreleased

- New: Drop Markers. Choose runes, misc items, uniques and set items, and MapSense announces their drops with a chat line, a pop-up and a light beam. It is off by default: turn on Enable Drop Markers in the MapSense menu.
- Name items before identification, an option in Drop Markers, shows a unique or set item's own name instead of its rarity and base.
- Works next to PD2R's loot filter on D2RLoader 1.4.2. MapSense follows the extra jumps that loader puts around the filter's automap hook; before, monster markers, map labels and Reveal Map turned off.
- When preparing an act's map in advance fails, the log names that act.

## MapSense 2.3.1 - Unreleased

- The map-seed picker works on D2RLoader 1.4.2. The loader now sends the map-seed hook through its own code, which MapSense did not recognize.
- Built with PluginSDK 0.6.0. The localization service is asked for version 2 only.
- Removed the unused check of the gold pickup code, which D2RLoader 1.4.2 replaces.

## MapSense 2.3.0 - Unreleased

Thanks to [latedozer](https://github.com/latedozer), who did this update in
the MapSense fork and contributed it back to the Suite.

- Added D2RLoader 1.4 support. MapSense finds the game code it uses by its own bytes, so it no longer depends on one D2RLoader or D2RCore build.
- Coexists with other plugins that hook the same game functions.
- When the game code for a feature is not found, only that feature turns off. The rest of MapSense keeps working.
- Runs under Proton and Wine, with a Linux build (clang and mingw-w64).
- One map helper now runs for the whole game session, instead of a new helper for each route, label or map request.
- Map helpers that you wait on run at normal priority, so a busy PC no longer makes GPS routes and labels time out.

## Floating Damage 1.5.4 - 2026-11-02

- Fix startup refusal when Reimagined Maps redirects the stat reader.
- Validate the witnessed Maps 0.12.1, 0.12.4, and 0.12.5 reader and ownership state while retaining Core and independent setter checks.
- Preserve Maps' reader and stat modifiers; configuration and MapSense overlay sharing remain unchanged.

Release x64 and offline compatibility checks passed for the preceding private
candidate. Final artifact checks are recorded with the individual Hub package.
Startup, visible gameplay, persistence, and multiplayer remain unqualified.

## [1.4.2] - 2026-09-20

This is strictly a MapSense update. All other Suite components remain unchanged
from 1.4.1.

### MapSense 2.0.2

- Reveal Map now remembers your preference while GPS navigation remains available independently.
- Settings save automatically when changed through the in-game menu.
- Custom navigation destinations added manually to the TOML are preserved when settings are saved.
- The settings menu and all its sections start closed when entering a game.
- Added red navigation lines for the Moldy Tome in Stony Field, Radament in Sewers Level 3, Frozenstein in Frozen River, and Nihlathak in Halls of Vaught. Frozenstein replaces the Anya destination.
- Added clearer custom navigation examples using either an area ID or an English name. These instructions remain in the TOML after settings are saved.

After manually editing custom destinations, save the TOML and fully restart D2R
to load the updated list.

## [1.4.1] - 2026-09-19

- Improved compatibility with CelestialRay's Suite across the known plugin overlaps.
- Updated MapSense 2.0.1 with Izual navigation, clearer map labels, improved renderer startup and Engine Stability compatibility.
- Fixed Equipped Item to Cube 1.0.4 under D2RLoader 1.3.
- Fixed the Remote Stash 2.3.2 Inventory button under D2RLoader 1.3.
- Updated Armageddon-Hurricane CtC Fix, Bulk Currency Deposit, Burn Damage Fix, Cast Triggers, Ethereal Item Rules, Floating Damage, Larzuk Sockets, MassID, PlayerX Scaling Tweaks and Prevent Merc Death in Town for safer coexistence.
- Retired Charm Aura Trigger Fix in favor of the external CelestialRayOne Aura Reactivation plugin.
- Preserved existing TOML and JSON configuration files during updates.

## [1.4.0] - 2026-09-17

Suite 1.4 updates the following plugins for D2RLoader 1.3:

- Bulk Skill Point Allocation 1.3.5
- Burn Damage Fix 1.1.0
- Cast Triggers 1.1.0
- Charm Aura Trigger Fix 1.7.0
- Floating Damage 1.5.0
- Larzuk Sockets 1.1.0
- MassID 2.1.0
- Prevent Merc Death in Town 1.1.0
- Vendor Stock Refresh 2.1.0

### PlayerX Scaling Tweaks 1.0.0

Added expanded `/players` controls, including configurable command limits,
minimum difficulty, separate monster scaling caps, and optional NoDrop party
simulation. An optional Battle.net-style simulation mode can use connected
players for scaling.

### MapSense 2.0.0

MapSense now includes GPS route lines for Walk/Run mode and Teleport mode. GPS
lines automatically draw the fastest route to a destination and reconnect as
your character moves. This is especially helpful on closed maps with corridors,
doors, walls and other obstacles.

### Repair Costs Cap 1.4.5

Repair Costs Cap can now use separate limits for individual item repairs and
Repair All. Existing configurations remain compatible: the previous limit
continues to apply to both types of repairs until separate limits are configured.

### Four Character Item Codes

New patch: Four Character Item Codes allows modders to use four-character item
codes, expanding the previous three-character limit.

### No Gold Loss on Death

No more losing or dropping gold upon death.

### Removed

- ISC12 and its D2R Save Converter are no longer included because D2RLoader 1.3
  now handles their expanded item-stat and save features.
- Extended Act Level IDs is no longer included because it is now a native
  D2RLoader feature.
- Ground Item Label Limit 64 and Ground Item Label Limit 128 are no longer
  needed because D2RLoader now provides this feature.
- Normal Area Scaling is no longer distributed with the Suite. Yinyin's working
  alternative is recommended instead.
- Player Difficulty Overrides is no longer included because PlayerX Scaling
  Tweaks provides more player-count and monster-scaling controls.

### Configuration files

Do not overwrite existing configuration files. MapSense upgrades its existing
configuration automatically, and Repair Costs Cap continues to support its
previous single-limit setting. When installing PlayerX Scaling Tweaks for the
first time, copy its included configuration file; the two new optional patches
do not use configuration files. The other D2RLoader 1.3 updates require no
configuration changes.

## [1.3.3] - 2026-09-05

This release updates **MapSense to 1.0.2** and **Resistance Floor to 1.0.2**. All other plugins and patches retain their versions from Suite 1.3.2.

### MapSense 1.0.2

- Fixes map overlays disappearing when New Stats, New Skills or Quest Log notifications appear.
- Keeps overlays visible when an unrecognized UI state does not represent a blocking panel.
- Fixes vanilla map labels and objects without requiring `-txt`.
- Makes menu localization independent of the mod’s TXT files.
- Adapts label sizes and spacing to the current resolution, including changes made while playing.
- Improves Chinese, Japanese and Korean font selection and glyph coverage.
- Fixes a shutdown cleanup issue and reduces repeated startup warnings.
- Improves map generation portability and reveal accuracy for custom levels.

### Resistance Floor 1.0.2

- Removes the D2R build-number restriction. Loading now depends on validation of the native code and layouts used by the plugin.
- Preserves existing resistance-floor behavior and configuration.

### Installation

Replace the updated plugin files. For MapSense, keep its included map generator executable beside the DLL. Preserve your existing configuration files.

## [1.3.2] - 2026-09-04

This hotfix updates four plugins for D2RLoader 1.2.1. All other Suite 1.3.1
files remain unchanged.

### Fixed

- MapSense 1.0.1 now loads alongside Bind And Summon 1.4.4 and works with
  D2RLoader 1.2.1.
- Floating Damage 1.4.3 now works correctly when MapSense is installed. They
  can work together or separately.
- ISC12 1.0.2 now loads with D2RLoader 1.2.1.
- Vendor Stock Refresh 2.0.2 now works with D2RLoader 1.2.1.

### Important ISC12 notice

**Important : most users should not install ISC12.**

Install ISC12 only when a mod specifically requires it. Your existing
characters and shared stashes will not load while ISC12 is installed because
it uses a different save format.

ISC12 is intended only for mods that need more item-stat entries than the base
game supports (ItemStatCost IDs above 511). The mod author will tell you
whether ISC12 is required and whether your existing save files must be
converted.

**If you are unsure, do not install it.**

## [1.3.1] - 2026-09-03

This complete release includes 24 plugins, 17 patches, and two bundles.
It contains 7 new plugins and 1 new patch.

### Hotfix

- ISC12 1.0.1 and Vendor Stock Refresh 2.0.1 are now compatible with D2RLoader 1.2.1.
- Multiplayer setup checks now cover all 12 configurable Suite plugins.

### New plugins

- Cast Triggers 1.0.0.
- Armageddon-Hurricane CtC Fix 1.0.0.
- Resistance Floor 1.0.1.
- MapSense 1.0.0.
- Extended Act Level IDs 1.0.0.
- ISC12 1.0.1 with D2R Save Converter 1.0.0.
- Burn Damage Fix 1.0.1.

### New patch

- Shadow Master AI Fix.

### Updated

- Steam users on latest patch will now be able to load plugins.
- Remote Stash 2.3.1 fixes behavior inconsistencies and lets each active mod use its MPQ to automatically apply its own placement and sprites to the global Remote Stash button.
- Bulk Currency Deposit 1.1.2 fixes a tooltip conflict with D2RLoader's native Stat Ranges feature and updates its button sprite to better match the regular Inventory panel.
- Suite downloads now use paths supported by D2RMM Custom for D2RLoader.
- D2R Save Converter is included inside the ISC12 download.

### Removed

- Ground Item Label Limit 64 and 128 are no longer included because D2RLoader provides this feature natively.
- Normal Area Scaling is no longer included because Yinyin has a working patch and mine apparently didn't work.

## [1.3.0] - 2026-09-03

Suite 1.3.0 includes 24 plugins, 17 patches, and two bundles.

### New plugins

- Cast Triggers 1.0.0.
- Armageddon-Hurricane CtC Fix 1.0.0.
- Resistance Floor 1.0.0.
- MapSense 1.0.0.
- Extended Act Level IDs 1.0.0.
- ISC12 1.0.0 with D2R Save Converter 1.0.0.
- Burn Damage Fix 1.0.0.

### New patch

- Shadow Master AI Fix.

### Changed

- Suite plugins no longer reject Steam users running D2RLoader on the latest Steam patch solely because Steam uses a different D2R build number.
- Remote Stash 2.3.0 fixes behavior inconsistencies and lets each active mod use its MPQ to automatically apply its own placement and sprites to the global Remote Stash button.
- Vendor Stock Refresh 2.0.0 now works with D2RLoader 1.2.
- Bulk Currency Deposit 1.1.1 fixes a tooltip conflict with D2RLoader's native Stat Ranges feature and updates its button sprite to better match the regular Inventory panel.
- Suite downloads now use paths supported by D2RMM Custom for D2RLoader.
- D2R Save Converter now ships inside the ISC12 download.

### Fixed

- Fixed Hit Chance limits in game and on the Character Screen.

### Removed

- Removed both Ground Item Label Limit patches because D2RLoader 1.2 includes this feature.
- Normal Area Scaling is no longer distributed because Yinyin has a working
  patch and mine apparently didn't work.

## [1.2.0] - 2026-08-20

### Added

- Added Bulk Currency Deposit 1.0.0. It transfers supported stackable
  currency items from the player inventory to their assigned native or
  mod-specific stash slots. Its `Bulk Currency Deposit` action defaults
  to `Shift+D` in D2RLoader Controls, and its optional Inventory button and
  position are configured in TOML.

### Changed

- Release downloads now contain only game-ready DLL and configuration files;
  README files remain in the repository.
- Floating Damage 1.4.0 now registers `Toggle Floating Damage` in the native
  D2RLoader Controls menu with `Shift+Z` as its default binding. Its obsolete
  TOML hotkey, private Windows polling, mouse bindings, and static DPS binding
  hint were removed. Existing `[hotkey]` tables remain accepted as ignored
  migration data; bindings are now owned exclusively by D2RLoader Controls.

### Removed

- Retired Transmute Hotkey because D2RLoader now provides the native
  `cube_transmute` action in its Controls menu. Upgraders must manually remove
  `plugins/d2rl-ruffneckk-transmute-hotkey.dll` and
  `config/ruffneckk-transmute-hotkey.toml`, because extracting a new archive
  cannot delete files left by an older installation.

### Fixed

- Floating Damage 1.4.0 now composes through one D2RLoader-managed inline
  hook at `STATLIST_SetUnitStat`, including Poison Energy Shield 0.2.0,
  while still rejecting untracked, byte-patched, or multiply owned entries.
  The native-write and external-compatibility catalogs now pin this fourth
  composable call-through contract and reject owner or consumer drift.

## [1.1.0] - 2026-08-19

### Compatibility

- Added explicit D2R 3.3 support to all 17 plugin while retaining 3.2 support.
- If my plugins still loaded correctly on your setup after the update, you
 can ignore the updated files (except maybe for the specific
 Charm Aura trigger fix, look below)
- Updated every plugin to validate the actual running D2R build instead of
  relying on the mod's `DataVersionBuild` value.
- Verified the complete Suite on D2R 3.3, including all plugins and memory
  patches.

### Changed

- Every plugin download now includes its configuration file.
- TOML configurations no longer require an initial D2RLoader launch to be
  created. Automatic generation remains available as a fallback.
- Potion Auto Pickup now includes a practical example configuration: Health
  uses belt columns 1-2, Mana uses column 3, and Rejuvenation uses column 4.
- Floating Damage now exposes a versioned shared overlay API for compatible
  plugins.

### Fixed

- Charm Aura Trigger Fix now preserves the game's charm eligibility
  rules instead of reactivating charms that should remain inactive
  (for inventories with Charm Zones)

### Documentation

- Updated the requirements for D2R 3.2 and 3.3
- Corrected the Floating Damage credits and third-party notices.
- Credited Fr4nsson and D2R Damage Numbers for the original feature design.
- Credited locbones / D2RHUD-2.4 as the direct D3D12/ImGui implementation
  source.
- Added the original D2R Damage Numbers MIT license.

## [1.0.0] - 2026-08-18

- Initial public release of the RuffnecKk D2RLoader Suite.
