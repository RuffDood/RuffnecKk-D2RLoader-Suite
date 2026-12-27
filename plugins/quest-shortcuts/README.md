# Quest Shortcuts

Removes needless back-and-forth from four campaign quests of Diablo II: Resurrected.

| Quest | The game asks | With Quest Shortcuts |
| --- | --- | --- |
| Act 2, The Seven Tombs | Talk to Jerhyn, then to Meshif | Go straight to Meshif; he sails east |
| Act 3, The Golden Bird | Alkor, Meshif, Alkor, then Alkor again | Bring the Jade Figurine to Alkor; he gives the Potion of Life in the same talk |
| Act 4, Hell's Forge | Carry the soulstone and the hammer, then strike three times | Kill Hephasto, then click the Hellforge once |
| Act 5, Prison of Ice | Find Anya, go back to Malah for a potion, return | Click Anya once; she thaws |

The game itself still completes each quest and pays its rewards. If you carry the soulstone, the hammer or Malah's potion, the
quest uses it up as usual. Until Hephasto is dead, the Hellforge takes no soulstone.
Cain says his line but no longer hands one over.

## Requirements

- D2RLoader 1.4.2 or newer.

## Install

1. Close the game.
2. Copy `d2rl-ruffneckk-quest-shortcuts.dll` to `d2rloader/plugins/` in your game folder, or to
   `mods/<your mod>/d2rloader/plugins/` to use it with one mod only.
3. Start the game through D2RLoader.

To remove it, close the game and delete the DLL.

## Settings

The first start writes a settings file for the plugin `ruffneckk-quest-shortcuts` in D2RLoader's configuration folder. Each
shortcut has its own switch, and all are on. Restart the game after a change.

```toml
[shortcuts]
golden_bird = true
meshif = true
hellforge = true
anya = true
```

## Good to know

- **Multiplayer:** the shortcuts run in the game of the player who hosts it. They also work for players who join.
  As in the normal game, only the player who breaks the Hellforge completes that quest in that game. If you join a game whose host does not have the plugin, you see the new quest lines but the game's own rules apply.
- **Mods:** a mod that changes one of these quests can conflict with that shortcut. Turn that switch off.
- **Quest text:** the changed lines of Anya and the Hellforge are in English only. Other languages keep the game's lines. The
  plugin's lines replace a mod's own `vo.json` lines. Turn a shortcut off to get the mod's lines back.
- **Voices:** Cain's and Hadriel's recordings that no longer match are silent while the new text shows.
- **Alkor** still says to come back later when he takes the figurine; he pays right after that line.
- If a game update changes the code a shortcut needs, that shortcut turns itself off, alone or with others that need the same code, and D2RLoader's log says why.

## Credits

By RuffnecKk. The signature scanner is from d2rAI-toolkit, (c) 2026 Nugwa628 and contributors, MIT License; see
`third_party/d2rai-toolkit/LICENSE`. Settings are read with toml++ by Mark Gillard, MIT License.
