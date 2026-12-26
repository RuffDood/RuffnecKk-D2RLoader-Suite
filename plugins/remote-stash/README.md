# Remote Stash

Opens your personal and shared stash from anywhere. Move items and gold as you would at the chest in town.

## Controls

- **Keyboard:** `Shift+R` opens and closes the stash.
- **Controller:** hold `LB` and press the left stick to open it. `B` closes it.
- **Inventory button:** click the chest in the Inventory. It is mouse only.

You can change both shortcuts in the game's Controls menu, under RuffnecKk Suite.

## Good to know

- You can keep walking while the stash is open. To close it when you click the ground, set `keep_open_while_walking = false`. The stash that you open at the chest in town always closes as usual.
- To transmute, keep the Horadric Cube in your Inventory. The game does not transmute in a Cube that is in the stash, at the chest in town either.
- In a TCP/IP game, the host and the guest both need Remote Stash 3.0.0.
- If another plugin refuses a gold transfer on purpose, Remote Stash still makes it, also at the chest in town.

## Settings

`ruffneckk-remote-stash.toml` turns each shortcut and the button on or off, and sets the button's place, size and art.
A mod can bring its own button in `<ModName>.mpq/data/global/ui/layouts/ruffneckk-remote-stash/button.toml`.
Restart the game after you edit the file.

## Requirements

D2RLoader 1.4.2 or later.

## Install

Copy `d2rl-ruffneckk-remote-stash.dll` to one of these folders, then restart the game:

- every mod: `<D2R>/d2rloader/plugins/`
- one mod: `<D2R>/mods/<mod>/d2rloader/plugins/`
