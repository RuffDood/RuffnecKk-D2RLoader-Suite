# D2RLoader PluginSDK v0.5.0 upstream pin

This directory vendors the header surface of the PluginSDK promoted with
D2RLoader 1.4.1 (plugin ABI 5). Suite components move to it as they are ported
to D2RLoader 1.4; the others keep building against the v3 and v4 pins.

- Repository: https://github.com/D2RLoader/PluginSDK
- Tag: `v0.5.0`
- Commit: `8d6bf3633554800f0f870d9ae84fc1935ce223a3`
- Upstream commit date: 2026-12-06
- License: MIT; see `LICENSE`

The following files are copied byte-for-byte from that commit:

- `include/D2RLPlugin/*.h`
- `LICENSE`

Their SHA-256 values are listed in `UPSTREAM-SHA256.txt`. The local
`CMakeLists.txt` is a RuffnecKk integration adapter and is not an upstream
PluginSDK file.

Copyright (c) 2026 D2RLoader contributors. The vendored upstream files remain
subject to the included MIT license.
