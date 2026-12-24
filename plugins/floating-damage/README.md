# Floating Damage

An independently versioned RuffnecKk D2RLoader plugin with global or mod-local installation. Preserve existing compatible configuration when updating.

## Reimagined 3.1.1 bundle r15

Version 1.5.5 also admits the exact bundle-r15 Maps 0.12.5 reader through a complete additional profile. Earlier supported profiles, independent Core/ownership checks and existing features remain intact. Offline qualification is distinct from startup, gameplay, saves and multiplayer.

## Reimagined Bundle 16 compatibility

Version 1.5.6 admits the exact Reimagined 3.1.1 Bundle 16 Maps provider while retaining all earlier supported profiles and fail-closed checks. Private merged-installation startup evidence does not qualify these newly versioned Hub artifacts for gameplay, persistence or multiplayer.

## D2RLoader 1.4.2

Version 2.0.0 needs D2RLoader 1.4.2 or later (PluginSDK v0.6.0, plugin ABI 5). Hits, poison, burning and other life drains come from the loader's combat listeners. D2RLoader also draws the numbers and tells the plugin where each monster is on the screen. The plugin reads and changes no game code and hooks no DirectX function, so it works next to other plugins that do. Keep 1.5.6 on D2RLoader 1.3.

It works with and without MapSense, and a mod may rename the DLL.

Save the settings file while the game runs and the change applies at once. If it has a mistake, the settings in use stay and the log names the line. `floating-damage reload` does the same by hand and also tries missing fonts again. A saved `enabled` value turns the numbers on or off at once; saving another setting does not undo the toggle key. If `enabled` was `false` when D2R started, nothing was installed: after you set it to `true`, restart D2R. The log and the console say so.

Settings from earlier versions still work. `text_size` keeps its meaning. If a font is missing, `font_index` 0 is used and the log says so. Text is at most 512 px high.

Crushing Blow shows the life it removes, as physical damage. With hit combining on, the blow and a normal physical hit share one number. A critical hit, or one that is mostly elemental, keeps its own number. The shared number is the total.

Poison, open wounds, burning and other life drains add up in one running total for each monster, beside it and a bit smaller than a hit. It changes about 4 times a second, stays for a second after the last loss at its exact value, and then fades. The next effect starts from 0. Other hits never count into it, and drains never count into a hit's number.

Hits that come very fast go into the same total, because nobody can read that many numbers: ground fire of Meteor, Blaze, Fire Wall, or Inferno. The rule counts hits on one monster of one element that are no critical: from 12 within a second they join the total, and below 6 they get their own numbers again. The first hits keep their number. Weapon attacks measured 4 a second, so they stay apart. When several players hit one monster with the same element more than 12 times a second, those hits join the total too. Criticals and Crushing Blow always keep their numbers.

Quick hits on one monster still add up in one number. The small `+` numbers beside it, one for each added hit, are off by default. Set `show_tick_popups = true` and save the file to turn them on.

The settings of `[combining]`, `show_tick_popups` and `tick_popup_*` included, now apply to hits only. The total is always there and has no setting of its own: it uses `text_size`, the colors, the font and the outline. `max_numbers_on_screen` counts hit numbers and totals apart, so neither can push out the other. When there are too many totals, the one that waited longest for a new loss goes.

Numbers have the color of their damage type (`color_by_damage_type = true`). A physical critical uses the critical color, and an elemental critical its element's color at the critical size. Totals and the small `+` numbers follow the same rule. Open wounds uses `bleed`, a red-orange. A running total has the color of the element that removed the most life in it. With `false`, every number uses the normal and critical colors.

In a TCP/IP game, D2R works out all damage on the host. The host sends the visible numbers to its guests, about 8 times a second, so everyone sees the same numbers and the DPS counter shows the damage of the whole party. Each player keeps their own settings and toggle key. Host and guest both need Floating Damage 2.0, both in the mod folder or both in the global one. Without it on one side the game works as usual: a guest without it sees no numbers, a guest whose host lacks it sees none either, and the log says why. If the host started D2R with `enabled = false`, guests get no numbers; after that, the host's toggle key and `enabled` value change only the host's screen. A guest who is far away sees no number for a monster that is not loaded there, but its damage counts in the DPS counter. The host decides which hits join a running total, so that is the same for everyone. If the loader takes no more messages, numbers wait, add up, and are dropped after about a second; `floating-damage status` counts them.

Damage that a monster takes back from hitting you shows as a number too: the life it lost, after its resistance.

Limits:

- A Crushing Blow that another plugin applies itself, without the loader's Crushing Blow event, shows no number.
- Not measured in game: burning on a monster, and reflected cold, fire and lightning damage.
