# External Region Pak Recooking Guide (UE5.6 + RuneSchema RegionBridge v5)

> **Purpose:** Give region mod authors and build pipelines the exact UE5.6 cooking and packaging rules so external/mainland-adjacent regions stream cleanly into `L_World` with **zero zone-crossing freezes**, **zero black-screen lockouts**, and **< 50 ms mount overhead**.

---

## 1. Division of Responsibility: Cooked Pak vs. RegionBridge Glue

`RuneSchema.RegionBridge` (BridgeVersion `5`) is strictly **lean cooked-pak mount glue** — it does **not** run WorldBuilder runtime emulation, mainland cell-edit ticking, GPU `ReadRenderTarget` fog redraws, overlap volumes, or ground-safety loops.

| Responsibility | Owner |
|---|---|
| Landscape, static meshes, collision, lighting, RVT, foliage, placed actors, baked `AMapRegion` actors, map overlay texture (`UTexture2D`) | **Your cooked `.umap` + `.pak`/`.utoc`** |
| Mounting the `.umap` after `DIM_Gameplay` + 1.5s settle (`ULevelStreamingDynamic::LoadLevelInstance`, background priority `0`), auto-allocating non-colliding `RegionID` (`1..63`), registering `AMapRegion`s with `WorldMapSubsystem` and drawing `MapLayer` on client map canvases, enrolling Weather / UtilityMagic tags, ensuring far-region building cell | **`RuneSchema.RegionBridge`** |

---

## 2. World-Partition Blending Rules (Prevents Temple Woods / Zone-Crossing Freezes)

RSDragonwilds' `L_World` is a **World Partition** map. Every player character carries a `UWorldPartitionAwareComponent` that watches `UWorldPartitionSubsystem` for pending cells in `TargetGrids`. If a mounted mod sublevel injects unresolvable or pending World Partition cells into `L_World`, `WorldPartitionAwareComponent` freezes the player (`UDominionMovementComponent::FreezeCharacter`), holds `bWorldLoadedAroundCharacter = false`, and leaves `UFadeSubsystem` opaque when spawning in or crossing into adjacent mainland zones (such as Temple Woods).

### Required `.umap` Cook Rules
1. **Disable World Partition on the region `.umap`:**
   - In Unreal Editor: `World Settings → World Partition → Enable World Partition = false` (use a standard streaming sublevel / LevelInstance `.umap`, **not** a World Partition persistent map).
   - Do **not** include `UWorldPartition`, `UWorldPartitionRuntimeSpatialHash`, `AWorldPartitionMiniMap`, or `AWorldPartitionHLOD` objects inside the cooked `.umap`.
2. **Disable Spatial Loading on all actors in the sublevel:**
   - Every actor inside the region `.umap` must have:
     - `bIsSpatiallyLoaded = false`
     - `RuntimeGrid = None`
   - Do **not** ship `__ExternalActors__/` or `__ExternalObjects__/` (OFPA) folders for the region sublevel — all actors must be saved directly inside the `.umap` package.
3. **Use Native `ALandscape` (`ULandscapeHeightfieldCollisionComponent`) for Outdoor Terrain (Recommended) & Bake Collision Cleanly:**
   - For Unreal Editor-authored outdoor landmasses, prefer a native **`ALandscape`** actor inside your non-World-Partition `.umap` so Unreal cooks a real **`ULandscapeHeightfieldCollisionComponent`** (native heightfield collision, footstep physical materials, RVT/foliage blending, and primary `MapTravel` ground detection).
   - For static-mesh islands, ruins, docks, or Blender/WorldBuilder-exported terrain (`AStaticMeshActor`), ensure full cooked simple+complex collision (`CollisionEnabled = QueryAndPhysics`, `BlockAll`) and valid world bounds so both movement and `MapTravel`'s static-mesh ground fallback work cleanly.
   - Avoid overlapping vanilla mainland terrain collision at the seam; blend terrain edges cleanly with skirts/slopes rather than runtime cell hiding.
4. **No Blocking Startup Loads Inside Blueprint `BeginPlay`:**
   - Do not call `FlushAsyncLoading` or synchronous `LoadAsset_Blocking` loops during `BeginPlay` of placed sublevel actors. Keep level-specific visual/RVT initialization lightweight and asynchronous.

---

## 3. Native `AMapRegion` Actors & Region Bounds

- **Preferred (Cooked `AMapRegion`):** Place your region's `AMapRegion` actor(s) directly inside the cooked `.umap` with proper volume/bounds and region metadata. `RegionBridge` will automatically adopt them on mount, assign non-colliding `RegionID`s (`1..63`), and register them with `WorldMapSubsystem`.
- **Fallback (JSON bounds):** If your `.umap` does not contain baked `AMapRegion` actors, declare the bounds in `regions/*.jsonc` and `RegionBridge` will register lightweight transient `AMapRegion` fallbacks.
- **Discovery identity.** ID 0 belongs to Ailddinas on the surveyed mainland. The current mainland uses IDs 0–33. Use the same unique pins on every client and server. RegionBridge reserves declared regions first, moves a displaced mod to a free bit if a native actor takes its ID, and logs skipped duplicate or exhausted requests. Saved discovery bits remain unchanged.
- **Cooked reservations.** To reserve an actor's ID before streaming, provide a `NativePak` declaration with its attached level, a unique matching `RegionTag` in that level and a `RegionId` in 1–63. Use one registration path per region.
- **Far Regions (Off-Mainland Islands):** If your region center lies outside the vanilla mainland envelope (`X < -450000 || X > 350000 || Y < -250000 || Y > 280000`), `RegionBridge` automatically ensures a global building cell so player-placed structures work normally.

---

## 4. Minimal `regions/*.jsonc` Manifest (`NativePak: true`)

Place a single lean JSONC descriptor under `<ModId>/regions/<region>.jsonc`:

```jsonc
{
  "NativePak": true,
  "Id": "WitheringGladeLowland",
  "Name": "Withering Glade Lowland",
  "World": "/Game/Maps/World/L_World.L_World",
  "Level": "/Game/Mods/YourMod/Maps/L_YourRegion",
  "Origin": { "X": 163800, "Y": -110050, "Z": 0 },
  "Rotation": { "Pitch": 0, "Yaw": 0, "Roll": 0 },
  "Bounds": {
    "Min": { "X": 135000, "Y": -140000, "Z": -10000 },
    "Max": { "X": 195000, "Y": -80000, "Z": 30000 }
  },
  "MapLayer": {
    "Texture": "/Game/Mods/YourMod/Map/T_YourRegion_Map.T_YourRegion_Map",
    "ZOrder": 1
  }
}
```

- `Level` is the cooked package path of your non-WP `.umap` (without `.umap`).
- `Origin` / `Rotation` places the streamed sublevel in `L_World` space.
- Optional `Weather` and `UtilityMagic` tag arrays are enrolled natively by `RegionBridge` without any tick hooks.

---

## 5. Native UE5.6 Content Plugin Pak Layout

Pack your cooked region assets as a standard UE5.6 Content Plugin under `<ModId>/paks/<ModId>/`:

```text
ue4ss/Mods/RuneSchema/mods/<ModId>/
├── mod.json
├── regions/
│   └── <region>.jsonc
└── paks/
    └── <ModId>/
        ├── <ModId>_P.pak       # Contains ../../../RSDragonwilds/Plugins/<ModId>/<ModId>.uplugin + AssetRegistry.bin
        ├── <ModId>_P.utoc      # Cooked .umap, meshes, textures, materials, AMapRegion assets
        └── <ModId>_P.ucas
```

- **Never** pack `../../../RSDragonwilds/AssetRegistry.bin` (that shadows vanilla's root `AssetRegistry.bin`).
- Use `../../../RSDragonwilds/Plugins/<ModId>/<ModId>.uplugin` (`"CanContainContent": true`) + `../../../RSDragonwilds/Plugins/<ModId>/AssetRegistry.bin` (see [native-pak-guide.md](native-pak-guide.md)).

---

## 6. Recook Verification Checklist

After recooking and installing the region pak, verify in `RuneSchema.log`:

1. **Fast Mount (< 50 ms):**
   ```text
   Plugin RuneSchema.RegionBridge: Mounted cooked pak level '/Game/Mods/.../L_YourRegion' at (...) in '/Game/Maps/World/L_World.L_World'.
   Plugin RuneSchema.RegionBridge: Registered ... MapRegion actor(s) in WorldMapSubsystem.
   Plugin RuneSchema.RegionBridge: Prepared 1 cooked MapLayer(s) for native map canvases.
   ```
2. **Zero Zone-Crossing Freezes:**
   - Spawn inside an adjacent vanilla zone (e.g., Temple Woods) and walk/ride across the boundary into and out of your region.
   - Confirm movement resumes when World Partition releases its locks. Test a cold load and reconnect on mainland terrain as well as a region crossing. Check that the character stays on the intended floor without a fall or respawn.
3. **Clean Re-Entry:**
   - Return to Main Menu (`L_FrontEnd`) and re-enter `L_World` in the same session.
   - Open the world map and move the view over the custom region. Check the log for `Attached MapLayer`. Pan and zoom across its edge. The mainland should stay visible through transparent pixels.
   - Travel into the region with NativeMinimap enabled. Rotate the player and compare a known landmark on both maps. Close and reopen the map and check that each canvas has one copy per layer.
4. **Cross-Platform Parity:**
   - The same cooked pak works identically on **Steam (`Win64`)**, **Game Pass (`WinGDK`)**, and **Dedicated Server (`Win64`)**.
