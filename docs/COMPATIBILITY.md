# Platform and multiplayer support

RuneSchema uses **one unified mod format and one release archive** across Steam,
Epic, Xbox Game Pass, Windows Dedicated Servers, and Linux/Proton. Mod authors
write the same JSON/JSONC definitions once; only the stock UE4SS installation
and binary directory differ by platform.

| Platform | Binary / UE4SS path | Notes |
| --- | --- | --- |
| **Windows · Steam / Epic** | `RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/` | Standard `Win64` UE4SS installation. |
| **Windows · Xbox Game Pass** | `Content/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema/` | Requires Game Pass WinGDK UE4SS signatures/offsets in your UE4SS install. |
| **Windows · Dedicated Server** | `RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/` | Same unified binary as Steam/Epic. See [Dedicated setup](servers/dedicated-setup.md). |
| **Linux / Steam Deck (Proton)** | `RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/` | Uses uncompressed DLLs and Proton `WINEDLLOVERRIDES`. See [Wine & Proton guide](experimental/COMPATIBILITY.md). |

## Character saves

The underlying character data is the same across storefronts, but each platform
stores saves differently. Steam and Epic use standard local save files; Xbox
Game Pass uses the Xbox save container.

RuneSchema does not move saves across storefronts and does not directly rewrite
an Xbox save container. It validates and cleans supported character entries
while the game loads them, then lets the game and store save normally.

## Multiplayer & co-op

Every player should use the same gameplay-changing mod set whenever a mod adds:

- items, equipment, or skills;
- recipes or crafting stations;
- quests, dialogue, or events;
- enemies, loot drops, or vendors;
- combat, magic, or equipment behavior.

Visual-only changes may not be needed on a headless dedicated server, but every
client that displays a new mesh, icon, material, sound, or UI element needs the
matching cooked PAK content.

The host or dedicated server decides gameplay outcomes. Clients still need
matching item and recipe definitions so those outcomes display and interact
correctly. See [Client and server parity](servers/mod-parity.md).

## Game updates

A game update can move cooked assets, rename reflected fields, or change engine
startup timing. After a game update:

1. Back up important character and world saves first.
2. Confirm your UE4SS and RuneSchema versions support the new game build.
3. Test with a small mod set before re-enabling your full load order.
4. Check `UE4SS.log` and the [Diagnostic Code Explorer](ERROR-CODES.md) for any
   unresolved paths or unavailable features.
5. Verify first world entry, return to menu, and world re-entry before resuming
   normal play.
