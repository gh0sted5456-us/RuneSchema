# RuneSchema 1.0.7

## Changes since 1.0.6

- **Faster startup and registration (client & dedicated server):**
  - Added sliding-window UE5 async asset prefetching across cooked recipes and manifest item lanes, alongside one-time static `LoadAsset_Blocking` contract validation and stack parameter frames.
  - Added an EXE+PAK-fingerprinted cooked building actor validation cache, single-pass building batching, and cached catalogue/property lookups. Clients store caches per executable under `%LOCALAPPDATA%\RSDragonwilds\RuneSchema\cache\`; dedicated servers store `server_`-prefixed caches under `<ServerRoot>\RSDragonwilds\Saved\RuneSchema\cache\` with zero AppData writes.
  - Added PE-fingerprinted positive and negative RVA caching for native discovery and RegionBridge, guaranteed background PAK census reuse, faster cooked shard JSON parsing, and zero-copy string reads across registries.
- **World save, SPUD cleanup & stability preservation:**
  - Fixed active world SPUD load target resolution (native C++ `USpudSubsystem::LoadGame` hook + dedicated-server `LOCALAPPDATA` `SaveGames` fallback) and added persisted save-registry snapshots so mod cleanup and world transitions stay scoped to the active world without stale state or unintended resets.
  - Added structural stability preservation to `WorldBuildingSavePreflight`: when an uninstalled building mod's load-bearing pieces are removed, connected surviving vanilla and unaffected-mod neighbors are anchored (`bForceMaxStability = 1`) so Dominion's stability solver does not collapse connected structures on load (with matching Game Pass byte-verification), and `RestorePieces` restores symmetric neighbor back-links when the mod returns.
- **Temple Woods / far-region stability & mount control recovery (`RegionBridge` & `PlayerControlRecovery`):**
  - Replaced RegionBridge's global `(0, 0)` `ACellBuildingManager` with spatial far-region building cells (`bIsGlobal = false` on Dominion's native `25,200 cm` grid) so mainland world-partition streaming around Temple Woods is never stalled.
  - Updated `PlayerControlRecovery` to treat `DIM_Mounted`, pilotable, and occupant input modes as active gameplay modes (preventing mount lockouts during partition transitions) and to automatically clear permanently orphaned `PieceIDToPendingSpawn` entries on spatial `ACellBuildingManager` cells once World Partition streaming, SPUD restoration, and pending loads are completely idle.
- **Gentler multiplayer mod-mismatch handling:**
  - Added per-lane best-effort network identity alignment, non-blocking build notices, partial building authority counts, and quieter optional presentation diagnostics so an unrelated mismatch in one lane no longer blocks matching lanes.
- **Split & combined Vortex FOMOD installers:**
  - Ships three Vortex FOMOD packages: `RuneSchema-1.0.7-Vortex.zip` (Combined RuneSchema + Helpy), `RuneSchema-Core-1.0.7-Vortex.zip` (Core runtime only), and `RuneSchema-Helpy-1.0.7-Vortex.zip` (standalone Helpy add-on for existing Core installs), alongside the universal manual ZIP.
- **Helpy navigation & customization:**
  - Added the `Ctrl+K` Quick Jump palette, cleaner sidebar navigation, configurable startup HUD version override (`helpyHudVersion`), and clearer server mod-version mismatch guidance.

## Updating

Close Dragonwilds and exit Helpy, and stop dedicated servers before updating. Back up character and world saves, settings, activation keys, and add-ons. Update clients and servers together using the same `1.0.7` release while keeping your matching UE4SS v4.0.0+ installation. See [installation](INSTALLATION.md) and [Vortex installation](VORTEX-INSTALLATION.md).
