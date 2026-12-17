# RuneSchema Region Bridge cooked content

Runtime plugin distribution: `source/plugins/RuneSchema.RegionBridge`.

This content plugin ships two pure `/Script/Engine` Blueprint actors (zero Dominion C++ dependencies):
- `/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeVolume` (parent: `/Script/Engine.TriggerBox`)
  - `PrimaryActorTick.bCanEverTick = false`, `bReplicates = false`, `RegionKey` (`FString`), and EventGraph overrides forwarding `ReceiveActorBeginOverlap` / `ReceiveActorEndOverlap` to `RS_OnRegionEntered(AActor* OverlappingActor)` and `RS_OnRegionExited(AActor* OverlappingActor)`.
- `/RuneSchemaRegionBridge/Blueprints/BP_RegionBridgeCoordinator` (parent: `/Script/Engine.Actor`)
  - `PrimaryActorTick.bCanEverTick = false`, `bReplicates = false`, `ManagedObjects` (`TArray<UObject*>` GC root array for runtime Fog of War render targets), `RS_BindLevelStreaming(ULevelStreaming* StreamingLevel)` binding native `OnLevelLoaded` / `OnLevelShown` / `OnLevelHidden`, and native `FTimerManager` callbacks (`RS_OnSyncTimer`, `RS_OnGroundSafetyTimer`, `RS_OnBannerTimer`, `RS_OnBannerWatchdogTimer`, `RS_OnFarNavTimer`, `RS_OnMembershipTimer`, `RS_OnCellEditTimer`, `RS_OnPatrolTimer`, `RS_OnCaveRiverTimer`).

## Local readiness

The cooked volume queues `RS_RequestLocalReadiness` on entry. The coordinator queues the same signal on a managed level becoming visible. Each uses a non-looping 50 ms Unreal timer on itself. Notifications during the delay coalesce. Both Blueprints remain Engine-only and do not replicate.

RuneSchema core checks the source class, current world and local controller. For a volume the pawn must still overlap. A coordinator signal requires a registered area covering the pawn. A valid event can start an idle partition check or bring the first existing streaming request forward. It cannot restart an active check, replenish retries, or grant readiness by itself.

The local handoff requires stable support and completed streaming. For custom areas, the declared sublevels must also be loaded and visible, and a short blocking terrain check must pass. The shared GameState and remote pawns are left alone. The existing native possession, freeze and walking checks still handle mainland crossings and missed events. Dedicated servers retain the existing authority path. There is no additional tick registration.

The private log uses `[REGION-CHECK]` for a queued verification and `[LOCAL-READY]` for a handoff result. A healthy entry or a check already underway may need neither message.

## Reproduce the cooked assets

Use a Windows Unreal Engine 5.6 installation with desktop C++ build tools and retoc 0.1.5. The editor target and minimal cook project are in `SourceReproduction/CookProject`. Use fresh project-owned working and output folders on F: or D:. The script stages the candidates separately from accepted files.

```powershell
$work = Join-Path (Split-Path $PWD.Path) '.work'
$run = Join-Path $work ('region-cook-' + (Get-Date -Format 'yyyyMMdd-HHmmss'))
& ./source/content/RuneSchemaRegionBridge/SourceReproduction/Build-RegionBridge.ps1 `
    -WorkRoot "$run/cook" -OutputRoot "$run/output" `
    -RetocExe "$work/gamepass-native-fix-20261208/tools/retoc/retoc.exe"
```

Check the commandlet and cook summaries, verify all container sizes and SHA-256 digests against `CONTENT-RECEIPT.json`, and confirm that both Blueprint exports reference the new callback. Adopt the editable assets, receipt and three container files together. Run the region bridge and quick launch contract tests. Package the cooked unit together with the corresponding native RuneSchema core.
