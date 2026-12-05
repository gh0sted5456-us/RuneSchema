# RuneSchema Region Bridge cooked content

Runtime plugin distribution: `source/plugins/RuneSchema.RegionBridge`.

This content plugin ships two pure `/Script/Engine` Blueprint actors (zero Dominion C++ dependencies):
- `/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume` (parent: `/Script/Engine.TriggerBox`)
  - `PrimaryActorTick.bCanEverTick = false`, `bReplicates = false`, `RegionKey` (`FString`), and EventGraph overrides forwarding `ReceiveActorBeginOverlap` / `ReceiveActorEndOverlap` to `RS_OnRegionEntered(AActor* OverlappingActor)` and `RS_OnRegionExited(AActor* OverlappingActor)`.
- `/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator` (parent: `/Script/Engine.Actor`)
  - `PrimaryActorTick.bCanEverTick = false`, `bReplicates = false`, `ManagedObjects` (`TArray<UObject*>` GC root array for runtime Fog of War render targets), `RS_BindLevelStreaming(ULevelStreaming* StreamingLevel)` binding native `OnLevelLoaded` / `OnLevelShown` / `OnLevelHidden`, and native `FTimerManager` callbacks (`RS_OnSyncTimer`, `RS_OnGroundSafetyTimer`, `RS_OnBannerTimer`, `RS_OnBannerWatchdogTimer`, `RS_OnFarNavTimer`, `RS_OnMembershipTimer`, `RS_OnCellEditTimer`, `RS_OnPatrolTimer`, `RS_OnCaveRiverTimer`).

When mounted, `RuneSchema.RegionBridge` drives region entry/exit, level streaming readiness, delayed banners, ground-safety holds, and Fog of War render targets entirely via Unreal's native overlap/streaming delegates and `FTimerManager` with **zero `EngineTick` registrations**.

To reproduce the cooked IoStore container (`RuneSchemaRegionBridge_P.pak/.utoc/.ucas`) and update `CONTENT-RECEIPT.json` (requires Unreal Engine 5.6 Editor closed / no Live Coding active, plus `retoc.exe`):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File source\content\RuneSchemaRegionBridge\SourceReproduction\Build-RegionBridge.ps1
```
