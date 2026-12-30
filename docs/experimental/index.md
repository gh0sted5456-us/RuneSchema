---
channel: experimental
hide:
  - toc
---

# Experimental integration

## Promoted in 1.0.7

See the [1.0.7 notes](../RELEASE-1.0.7.md) for startup/registry speedups (async prefetch, EXE+PAK-fingerprinted caches, server-root cache isolation), SPUD world-cleanup fixes, per-lane multiplayer mismatch tolerance, split Core/Helpy Vortex FOMOD packaging, and Helpy Quick Jump (`Ctrl+K`).

## In testing

- [Native loaders & schemas (17 new loaders)](reference/loaders/extended-loaders.md) documents `prayers` and all 16 newly exposed native Dragonwilds loaders (`farming`, `trees`, `loot`, `containers`, `perks`, `weaponeffects`, `abilities`, `followers`, `ai`, `weather`, `notifications`, `hooks`, `difficulty`, `emotes`, `statuseffects`, `runecrafting`), plus the 7 new `NativeRegistries` cooked PAK lanes and downloadable JSON schemas.
- [Startup HUD version](helpy-hud-version.md) explains automatic version updates and the optional display override.

- [Farm plot calls](FARM-ACTIONS.md) let Lua mods on the host read, water, till, plant, compost, harvest, and cure real farm plots (tested in single player and dedicated server on Steam; what joined clients see is not yet checked).

## Promoted in 1.0.6

[Custom landings](../modders/custom-regions.md#custom-landings-on-dedicated-servers) covers region packs and shared terrain. See the [1.0.6 notes](../RELEASE-1.0.6.md) for native character saves and recovery.

## Promoted in 1.0.5

These features are included in [RuneSchema 1.0.5](../RELEASE-1.0.5.md).

- [Honest Playthrough](../SETTINGS-MENU-ACCESS.md#honest-playthrough-in-helpy) lets hosts restrict individual Helpy actions.
- [Saved island arrivals](../modders/custom-regions.md#saved-island-arrivals) prioritize occupied terrain and check the floor after travel.
- [Reset Ground Position](../modders/custom-regions.md#reset-ground-position) adds **Z** to the pause menu for a character stuck in a floor.
- [Cooked weather profiles](../modders/custom-regions.md#cooked-weather-profiles) let region authors supply primary and alternative weather assets.

## Earlier changes

[Cooked maps and Helpy](modders/worldbuilder-map-export.md) explains how to share
one calibrated map across multiple islands. Helpy keeps the selected region
when the registry changes order. Multiplayer clients request registered terrain
on join. Solo games continue to load distant terrain on approach.

Dedicated servers leave incoming characters to the game and retain world cleanup.
Rate-limited placement diagnostics record the native result and any policy changes.
Routine startup and registry details now go to RuneSchema.log. The memory growth
warning checks each process separately over one minute.

[Region discovery IDs](modders/region-pak-cooking-guide.md) now share one allocation
plan for cooked and JSON regions. Official additions keep priority when IDs collide.

[Creature spawns in custom regions](reference/loaders/spawns.md) now respond to
player visits when a streamed level provides no World Partition cell.

The full world map now includes active custom regions in its drag limits.
Dragging over a distant island should keep the view on the island.
RegionBridge also recognizes grouped islands that share one cooked level
when loading a character, approaching an island or travelling with Helpy.

Future development remains in this area. The [character-sheet preview](CHARACTER-SHEET.md)
retains its explicit in-development and acceptance limits. Historical feature URLs
continue to lead to their promoted guides.

<!-- Historical section anchors retained during 1.0 promotion. -->
<span id="browse-experimental-guides-by-area"></span>
<span id="exp-title"></span>
<span id="highlights-in-10-pre-release"></span>
