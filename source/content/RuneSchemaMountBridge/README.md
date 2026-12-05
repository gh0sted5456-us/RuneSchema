# RuneSchema Mount Bridge cooked content

Runtime plugin distribution: `source/plugins/RuneSchema.RegistryBridge/paks/MountBridge` (`RuneSchemaMountBridge_P.{pak,utoc,ucas}`).

This shared content container ships two pure `/Script/Engine` Blueprint classes (zero Dominion C++ stub dependencies) mounted under `/RuneSchemaMountBridge`:

- `/RuneSchemaMountBridge/Blueprints/BP_RuneSchemaMountActor` (parent: `/Script/Engine.Actor`)
  - `PrimaryActorTick.bCanEverTick = false`, `bReplicates = true`, `SetReplicateMovement(true)`, `NetUpdateFrequency = 60.0`.
  - SCS hierarchy: `SceneRoot` (`USceneComponent`) -> `DisplayMount` (`USkeletalMeshComponent`) -> `DisplaySaddle` (`USkeletalMeshComponent`) + `RiderAnchor` (`USceneComponent`).
  - Replicated config/state payloads (`MountConfigPayload`, `MountStatePayload`), GC root array (`ManagedObjects`), native `FTimerManager` callbacks (`RS_OnServerFlightTimer`, `RS_OnClientVisualTimer`), and Blueprint-readable flight telemetry (`bMountActive`, `bGrounded`, `bBoosting`, `bHovering`, `FlightMode`, `FlightSpeed`, `ForwardSpeed`, `VerticalSpeed`, `ClimbPitch`, `BankRoll`, `BoostAlpha`, `ForwardInput`, `RightInput`, `VerticalInput`) so mod `UAnimBlueprint` graphs (such as `ABP_DragonFlight`) can animate directly from owning actor state without custom Blueprint flight code.
- `/RuneSchemaMountBridge/Blueprints/BPC_RuneSchemaMountBridge` (parent: `/Script/Engine.ActorComponent`)
  - `PrimaryComponentTick.bCanEverTick = false`, `SetIsReplicatedByDefault(true)`.
  - Replicated `ActiveMountActor` / `ActiveMountId`, `ServerUpdateMountFlightInput` & `ServerSetMountFlightAction` server RPCs, and event/timer callbacks (`RS_OnMountStateChanged`, `RS_OnMountWatchTimer`, `RS_OnClientInputTimer`).

To reproduce `RuneSchemaMountBridge_P.{pak,utoc,ucas}` and refresh `CONTENT-RECEIPT.json`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File source\content\RuneSchemaMountBridge\SourceReproduction\Build-MountBridge.ps1
```
