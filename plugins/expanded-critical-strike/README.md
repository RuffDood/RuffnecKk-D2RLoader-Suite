# Expanded Critical Strike

Lets Impale, Sacrifice and Smite use your weapon mastery critical chance, Critical Strike and Deadly Strike.

In the base game these three skills never roll for a critical hit. With this plugin, each swing rolls your weapon
mastery's critical chance, then Critical Strike, then Deadly Strike. The first success ends the rolls and doubles the physical damage once.

## Settings

D2RLoader creates `ruffneckk-expanded-critical-strike.toml` on the first start. Restart the game after a change.

| Setting | Default | What it does |
|---|---|---|
| `impale`, `sacrifice`, `smite` | `true` | Turns critical hits on or off for that skill. |
| `critical_affects_self_damage` | `true` | A critical Sacrifice also costs you more life. With `false`, the cost follows the damage without the critical bonus. |

## Good to know

- Only the player's own swings roll. Monsters and mercenaries do not change.
- A critical hit always doubles. Items that change the critical multiplier do not affect these hits.
- Plugins that react to critical hits, such as Cast Triggers, do not see these.
- The weapon mastery must fit the weapon in your hand. If several fit, the highest chance counts, not the sum.
- Smite uses the mastery of the weapon you hold, although it hits with the shield.
- With two weapons that need different masteries, the one in the right hand counts. The game can pick the other one for a normal attack.
- Throwing Mastery does not count, because these three skills are melee.
- If a mod already makes one of these skills deal critical hits, its damage can double twice. Turn that skill off here.
- With `critical_affects_self_damage = false`, a player who is almost dead can pay a little less life than the exact rule, and a critical hit on
  a target with flat damage reduction can cost a little more.
- A mod that replaces one of these skills may not benefit. In pd2rX, Impale is a passive, so its switch does nothing.
- In a TCP/IP game the host calculates damage, so the host needs the plugin.

`ecs-trace on` in the console logs every roll of the three skills to the plugin log. `ecs-trace off` stops it.

## Requirements

D2RLoader 1.4.2 or later.

## Install

Copy `d2rl-ruffneckk-expanded-critical-strike.dll` to one of these folders, then restart the game:

- every mod: `<D2R>/d2rloader/plugins/`
- one mod: `<D2R>/mods/<mod>/d2rloader/plugins/`

The plugin log then lists which skills are on. If the plugin cannot run, for example because its settings
file cannot be read, it stays off and the log says why.

## Credits

Made by RuffnecKk. [D2MOO](https://github.com/ThePhrozenKeep/D2MOO) and its contributors provided reference material on
how the original Diablo II handles these skills, and Necrolis pointed to the relevant source.
