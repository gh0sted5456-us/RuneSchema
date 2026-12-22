# RuneSchema 1.0.6

## Changes since 1.0.5

- RSSaves 1.4.2 accepts a valid native character save even when the game repeats or lowers its save counter. This fixes a multiplayer failure that could discard progress on autosave and disconnect. The same rule applies in solo play.
- RSSaves carries mod sections forward and checks that the platform saved the character before updating its local copy. It keeps up to four displaced revisions per character when the counter repeats or decreases.
- Dedicated servers find landing points across installed region packs. A new pack can supply its own terrain or share one cooked level across several destinations.
- RegionBridge checks each landing for ground, standing room, navigation and a short path. A failed landing resets its own check. If a shared level unloads, every landing that depends on that level must pass again.
- The map registry and creature visit tracking now support up to 256 areas across all mods. The game still has 64 discovery bits shared with official regions.

## Updating

Close Dragonwilds and Helpy and stop the server. Back up character and world saves, settings and add-ons. Update the complete RuneSchema folder on clients and servers together. Keep the matching UE4SS installation. See [installation](INSTALLATION.md) and [custom landings](modders/custom-regions.md#custom-landings-on-dedicated-servers).

The update cannot recreate progress that never reached a save. Region readiness reports do not delay server advertising or change login rules.
