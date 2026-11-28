# RSSaves

J4SSaves 1.3.2 by Jonesing4Space, bundled with RuneSchema as the `RSSaves`
core plugin (`dlls/plugins/RSSaves`). Player and modder guide:
[RSSaves character saves](../../docs/experimental/RSSAVES.md).

- `src/`: the plugin (`Bridge.cpp` holds the RuneSchema entry points) and its Lua scripts.
- `tests/`: the J4SSaves test suite, run by `build/build.ps1 -Tests` as `rssaves-*`.
- `MIGRATING-FROM-J4SSAVES.md`: what mods that used J4SSaves change (Lua and Blueprint: nothing; native: load RSSaves.dll).
- `BLUEPRINT-API.md`, `MODDER-GUIDE.md`, `MODDER-QUICKSTART.md`, `SAVE-DESIGN.md`, `FAQ.md`:
  the J4SSaves author guides. Every J4SSaves name they use still works.

Not under RuneSchema's MIT grant: see [license-jonesing4space.txt](license-jonesing4space.txt).
