# RuneSchema Mount Bridge cooked content

Runtime plugin distribution: `source/plugins/RuneSchema.RegistryBridge/paks/MountBridge` (`RuneSchemaMountBridge_P.{pak,utoc,ucas}`).

This shared content container ships two pure `/Script/Engine` Blueprint classes (zero Dominion C++ stub dependencies) mounted directly under `/Game/RuneSchema/MountBridge`:

- `/Game/RuneSchema/MountBridge/Blueprints/BP_RuneSchemaMountActor` (parent: `/Script/Engine.Actor`)
  - `PrimaryActorTick.bCanEverTick = false`, `bReplicates = true`, `SetReplicateMovement(false)`, `NetUpdateFrequency = 30.0`.
  - SCS hierarchy: `SceneRoot` (`USceneComponent`) -> sibling `DisplayMount` (`USkeletalMeshComponent`), `DisplaySaddle` (`USkeletalMeshComponent`), and `RiderAnchor` (`USceneComponent`).
  - Replicated config/state payloads (`MountConfigPayload`, `MountStatePayload`), GC root array (`ManagedObjects`), `ReceiveEndPlay` -> `RS_OnMountActorEndPlay` teardown callback, active-session `FTimerManager` callbacks (`RS_OnServerFlightTimer`, `RS_OnClientVisualTimer`), and Blueprint-readable flight telemetry (`bMountActive`, `bGrounded`, `bBoosting`, `bHovering`, `FlightMode`, `FlightSpeed`, `ForwardSpeed`, `VerticalSpeed`, `ClimbPitch`, `BankRoll`, `BoostAlpha`, `ForwardInput`, `RightInput`, `VerticalInput`) so custom `UAnimBlueprint` graphs can animate directly from owning actor state without custom Blueprint flight code.
- `/Game/RuneSchema/MountBridge/Blueprints/BPC_RuneSchemaMountBridge` (parent: `/Script/Engine.ActorComponent`)
  - `PrimaryComponentTick.bCanEverTick = false`, `SetIsReplicatedByDefault(true)`.
  - Replicated `ActiveMountActor` / `ActiveMountId`, `ServerUpdateMountFlightInput` & `ServerSetMountFlightAction` server RPCs, event-driven `RS_OnMountStateChanged` delegate callback (zero idle polling), and active-flight `RS_OnClientInputTimer` callback.

To reproduce `RuneSchemaMountBridge_P.{pak,utoc,ucas}` and refresh `CONTENT-RECEIPT.json`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File source\content\RuneSchemaMountBridge\SourceReproduction\Build-MountBridge.ps1
```
