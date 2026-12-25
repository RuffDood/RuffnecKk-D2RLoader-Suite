# Terror Zone Chests

In Hell, chests in a terrorized zone can drop every rune, up to Zod. Sparkling chests count too.

In the base game a chest stops at its own act's runes, even in a Terror Zone. Act 1 chests stop at Vex, and only Act 5
chests can drop Zod. With this plugin, every terrorized Hell chest uses the loot of the best Act 5 chests.

## Good to know

- High runes are still as rare as in Act 5 chests. The plugin adds no new odds.
- Terrorized chests also drop Act 5's item bases and use the odds of the mod you play.
- Normal and Nightmare chests, quest chests and chests with their own loot table do not change.
- Anything that opens like a chest counts, such as rat nests, some Arcane Sanctuary caskets and one kind of Act 5 barrel.
  Other urns and barrels should keep their own loot.
- There are no settings. Remove the DLL to turn it off.
- In a TCP/IP game, the host rolls the chests, so the host needs it.

## Requirements

- D2RLoader 1.4.2 or later.
- A mod whose `treasureclassex.txt` keeps the game's own Hell chest rows, such as `Act 5 (H) Chest C`. If that row is
  missing, chests keep their usual loot and the log says so.

## Install

Copy `d2rl-ruffneckk-terror-zone-chests.dll` to one of these folders, then restart the game:

- every mod: `<D2R>/d2rloader/plugins/`
- one mod: `<D2R>/mods/<mod>/d2rloader/plugins/`

The D2RLoader log then says `Terror Zone Chests 1.0.0 by RuffnecKk is on.` If it cannot run, the log says why.

## Credits

Made by RuffnecKk. The signature of the game's Terror Zone test comes from
[d2rAI-toolkit](https://github.com/synpoox/d2rAI-toolkit) (MIT, Nugwa628 and contributors).
