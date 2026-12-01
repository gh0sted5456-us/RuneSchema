# RuneSchema Region Bridge cooked content

Runtime plugin distribution: `source/plugins/RuneSchema.RegionBridge`.

This content plugin ships a single engine-only Blueprint actor:
- `/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume` (parent: `/Script/Engine.TriggerBox`)

It has zero Dominion C++ dependencies (pure `/Script/Engine`), `PrimaryActorTick.bCanEverTick = false`, `bReplicates = false`, a `RegionKey` (`FString`) variable, and Blueprint EventGraph overrides for `ReceiveActorBeginOverlap` and `ReceiveActorEndOverlap` forwarding to `RS_OnRegionEntered(AActor* OverlappingActor)` and `RS_OnRegionExited(AActor* OverlappingActor)`.

When mounted, `DragonWildsRegionLoader` spawns a transient `BP_RegionBridgeVolume` alongside each custom `/regions` `MapRegion`, resizes its `BoxComponent` to the region bounds, and observes `RS_OnRegionEntered` / `RS_OnRegionExited` via `ProcessEvent` with **zero `EngineTick` polling**.

To reproduce the cooked IoStore container (`RuneSchemaRegionBridge_P.pak/.utoc/.ucas`) and update `CONTENT-RECEIPT.json` (requires Unreal Engine 5.6 Editor closed / no Live Coding active, plus `retoc.exe`):

```powershell
powershell -ExecutionPolicy Bypass -File source\content\RuneSchemaRegionBridge\SourceReproduction\Build-RegionBridge.ps1
```
