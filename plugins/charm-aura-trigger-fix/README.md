# Charm Aura Trigger Fix

Starts the auras of your charms again after you die and restart in town.

When you die, the game stops every aura that your items give. Worn items start theirs again when you pick up your corpse.
Charms stay in your inventory, so nothing starts their auras again: they stay off, even after you change zone. With this
plugin they come back by themselves.

It only matters in a mod that has charms with an aura.

## Good to know

- Each aura comes back at the charm's own level. The charm stays where it is.
- If a charm also gives the skill on one of your mouse buttons, that skill stays selected.
- A charm that is not active, for example outside a mod's charm zone, does not start an aura.
- `charm-aura-trigger-fix` in the console shows how many auras were started again.

## Limits

- If one item has several auras, the game runs only one of them. This plugin does not change that.
- Not tested: guests in a TCP/IP game, and mods where you keep your worn items when you die.

## Requirements

D2RLoader 1.4.2 or later. Remove Aura Reactivation if you use it: both plugins restart charm auras.

## Install

Copy `d2rl-ruffneckk-charm-aura-trigger-fix.dll` to one of these folders, then restart the game:

- every mod: `<D2R>/d2rloader/plugins/`
- one mod: `<D2R>/mods/<mod>/d2rloader/plugins/`

The D2RLoader log then says `Charm Aura Trigger Fix 1.8.0 by RuffnecKk is active`, with the game build. If it cannot run, the log says why.

## Settings

`ruffneckk-charm-aura-trigger-fix.toml`. Restart the game after a change.

| Setting | Default | What it does |
|---|---|---|
| `[plugin] enabled` | `true` | Turns the fix on or off. |
| `[diagnostics] enabled` | `false` | Logs the first few restarts of a session. |

## Credits

Made by RuffnecKk. CelestialRayOne's Aura Reactivation covered this problem on earlier D2RLoader versions, and its source
helped to find the cause. This plugin shares no code with it.
