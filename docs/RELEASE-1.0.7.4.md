# RuneSchema 1.0.7.4

## Changes since 1.0.7.3

- **First-class Lightweight & InstancedMesh building integration (`DragonWildsBuildingModLoader`):**
  - Added `EffectiveRepresentationCategory` and `ValidateLightweightPiece` so building pieces using `EBuildingPieceRepresentationCategory::Lightweight` or `InstancedMesh` validate directly against `UBuildingPieceDerivedData` without requiring a `BuildableActor` or synchronously loading unused Blueprint actor classes at boot.
  - Updated `ApplyOverrides` to only require `BuildableActor` when actor-backed overrides (`Names.Interact`, `Names.World`, `Shelter`, `Health`, `Snapping`) are requested, allowing pure Lightweight pieces to use `Names.Catalogue`, `Placement`, `DerivedData`, `Stability`, and `Processing` overrides.
  - Updated `CloneBuilding` to preserve `PlugVisualizationComponentTemplate`, `NativeComponents`, and `EntityRepresentation` when creating private transient copies of `UBuildingPieceDerivedData`.
- **Eager `UBuildingPieceSubsystem` enrollment & `AssetNameToDataMap` sync (`DragonWildsBuildingModLoader`):**
  - Added `TryEagerSubsystemEnrollment()` during `GameInstanceInit` so modded building pieces receive positive `BuildingPieceDataIndex` values and full `UBuildingPieceSubsystem` map entries immediately at boot before the first world initializes, while keeping clean baseline restore and deterministic re-enrollment on `InitGameStatePre`.
  - Populated, snapshotted, and restored `UDominionAssetLoaderSubsystem::AssetNameToDataMap` alongside `PersistenceIDToDataMap` and `InternalNameToDataMap`.
- **Dedicated-server building placement guard & diagnostics (`RegistryBridge`):**
  - Updated `RegistryBridge::BlockBuildingRequest` to check `ControllerHasRemoteConnection(controller)` on authority so server-owned controllers without a remote `UNetConnection` execute directly against the server's own registry while preserving full peer verification for remote clients.
  - Promoted `[NETWORK][BUILDINGS-PENDING]` and `[NETWORK][BUILDINGS-LOCAL-ONLY]` notices to `ConsolidatedLog` so blocked placement diagnostics always appear in `RuneSchema.log`.

## Updating

Close Dragonwilds and exit Helpy, and stop dedicated servers before updating. Back up character and world saves, settings, activation keys, and add-ons. Update clients and servers together using `1.0.7.4` while keeping your matching UE4SS v4.0.0+ installation.
