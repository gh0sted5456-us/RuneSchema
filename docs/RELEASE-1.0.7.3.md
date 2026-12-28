# RuneSchema 1.0.7.3

## Changes since 1.0.7.2

- **Building actor ancestry support for `BP_BasePiece` (`DragonWildsBuildingModLoader` & `SpawnTools`):**
  - Updated `ValidateBuildableActor` (and the `ScopedCatalogueBatch` disk-cache base check) and Helpy's `VerifyToolBuildingCandidate` to accept concrete children of both the older `BP_BaseBuilding_BaseActor` hierarchy and the newer `BP_BasePiece` (`/Game/Gameplay/BaseBuilding_New/BuildingPieces/BP_BasePiece.BP_BasePiece_C`, used by Farming Plots) / `/Script/Dominion.BaseBuildingActor` hierarchy.
- **Zero-hitch auto-save pipeline (`RSSaves`):**
  - Added a low-priority background persistence worker (`AsyncSaveWork.h`) with a strict FIFO character queue and per-slot coalesced world-mirror queue, offloading multi-MB Steam `.sav` / Game Pass `.xav` world decompression + SHA-256 + rolling backups, post-commit SQLite journal/receipt fsyncs, `PreviewRecovery`, and portable JSON exports off the game and save threads.
  - Added a `GetFileAttributesExW` slot cache in Steam `Prepare()`, cached the `:memory:` SQLite validator in `NativeSaveJson::Inspect()`, made `Store::SyncSections()` read-only when no incoming sections need writing, cached negative `PendingBypass` checks, and switched `ProgressRetention` to `std::unordered_set`.
- **Faraway region streaming & Astral Gate / teleport fix (`RuneSchema.RegionBridge`):**
  - Added a post-settle (~8s) background warm-up on Solo worlds so faraway `.umap` regions and their Astral Gates / Lodestones load gently after initial mainland entry without slowing down world load.
  - Hooked native teleport, Astral Gate, Portal, and Lodestone events (`TryUsePortal`, `OpenPortal`, `OnInteractTeleportationObject`, `HandleLodestoneIconClicked`, `Server_TryTeleport`, `Server_Teleport`, `TeleportWithParams`, `TeleportToNamedLocation`, `Client_NotifyTeleportWithLoadingScreenBegin`), immediately elevating demanded and in-flight far-region streams to `NewPriority = 100` and allowing urgent `ArmSyncTimer` calls to preempt slower pending timers.
- **Building save-cleanup & base-preservation fixes (`SaveCleanup`, `DragonWildsBuildingModLoader`, `WorldCleanupPolicy`):**
  - Fixed the save-file cleanup pass removing `BuildingsUnlocked`, `BuildingPiecesNew`, and `BuildingsFavourited` records of still-installed building mods on world entry (PR #7); both character cleanup passes now verify building loader IDs first and fail closed (`WithdrawBuildingCleanup`, `[SAVE-CLEANUP][BUILDINGS][DEFERRED]`) if verification fails.
  - Fixed two ways a removed building mod could still empty a base (PR #8 + co-op listen-server host follow-up): dedicated servers and hosted co-op listen servers now run the world preflight on their own local SPUD world load (previously skipped because `USpudSubsystem::LoadGame` sets `bClientLoadingListen` to append `?Listen`), and one broken building mod no longer switches off world cleanup for the rest of the base (failed definitions are set aside and logged as `[SAVE-CLEANUP][BUILDINGS][BROKEN-MOD]`).

## Credits

- **Maxxfilth (SnackPacks)** — for finding the installed building-mod unlock/favorite cleanup bug (PR #7) and the dedicated-server/listen-flag & broken-mod base-wipe bugs (PR #8), providing root-cause analysis and reproduction logs, and contributing the patches and test coverage.

## Updating

Close Dragonwilds and exit Helpy, and stop dedicated servers before updating. Back up character and world saves, settings, activation keys, and add-ons. Update clients and servers together using `1.0.7.3` while keeping your matching UE4SS v4.0.0+ installation.
