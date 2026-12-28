# MassID

Hold Shift and right-click a Tome of Identify to identify your items. Each item costs one charge, unless you turn on free identification.

## Settings

`ruffneckk-mass-identify.toml`. Restart the game after a change.

| Setting | Default | What it does |
| --- | --- | --- |
| `enabled` | `true` | Turns the plugin on or off |
| `freeIdentification` | `false` | Identifies without using charges, even with an empty Tome |
| `includeCube` | `false` | Also identifies items in the Horadric Cube |
| `includePersonalStash` | `false` | Also identifies items in the personal stash |
| `includeSharedStash` | `false` | Also identifies items in the shared stash |
| `[diagnostics] enabled` | `false` | Logs clicks, requests and results |

The `mass-id` console command shows the settings and counters.

## Requirements

- D2RLoader 1.4.2 or later. On D2RLoader 1.3, keep 2.2.4 or earlier.
- In a TCP/IP game, the host and every guest need the same version and settings.

## How it works

The click, the request to the host, the item search and the charges go through PluginSDK 0.6.0 services. Nothing is hooked or patched.
The host calls one D2R function, the game's own identify, after a check of its first bytes. The SDK's `editItem` leaves the item out of the
Chronicle ([D2RLoader#264](https://github.com/D2RLoader/D2RLoader/issues/264)).
