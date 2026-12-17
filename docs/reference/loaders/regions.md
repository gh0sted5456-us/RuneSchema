# Regions loader (`/regions`)

The `regions` loader lets a RuneSchema mod declare custom world regions, map bounds, optional map images/textures, default teleport landing locations, markers, and cross-loader references in JSON or JSONC (`Mods/RuneSchema/mods/<YourMod>/regions/*.json(c)`).

Regions declared here load early in `PostEngineInit` (before `journal`, `lore`, `quests`, and `spawns`), populate the shared `MapRegistry` automatically, and support **live auto-reload** when edited.

## Quick Start: Mounting a Custom Cooked `.pak` Region (`NativePak`)

Custom regions ship as cooked `.pak` files containing your `.umap` (with your own terrain, `AMapRegion` actor + `BoundarySpline`, `ANavMeshBoundsVolume`, spawners, etc.) plus a `GameplayTagTableRow` DataTable for `Location.Region.<Id>`.

Bundle a single `RuneSchema/regions/<name>.json` file right inside your `.pak` (or in `Mods/RuneSchema/mods/<YourMod>/regions/`):

```jsonc
{
  "MyIsland": {
    "Title": "My Custom Island",
    "NativePak": true,
    "Level": "/Game/Mods/MyMod/L_MyIsland",
    "Origin": [250000, -150000, 0],
    "Min": [200000, -200000],
    "Max": [300000, -100000],
    "RegionTag": "Location.Region.MyIsland",
    "MapLayer": {
      "Texture": "/Game/Mods/MyMod/T_MyIsland_Map.T_MyIsland_Map"
    }
  }
}
```

When `L_World` finishes loading, `RuneSchema.RegionBridge` acts as lightweight mount glue:
- Requests the saved character's cooked floor before waiting for player readiness. All level requests use normal background priority.
- **Experimental distant terrain loading** keeps map artwork and region metadata available on mainland entry. Solo players and network clients request eligible detached levels when entering a 300 m approach area or activating a destination streaming source such as Helpy map travel. Mixed mainland attachments, uncertain bounds, unavailable triggers, listen hosts and dedicated servers keep immediate loading. Once requested successfully, a level stays loaded for the world session.
- A successful registration ends the sync timer. Failed requests retry after one, two and four seconds. Startup waits for player readiness and explicit registry changes remain separate.
- Adopts any cooked `AMapRegion` actors baked inside the streamed `.umap`, assigns a non-colliding `RegionID` bit (`1..63`) if needed, and registers them with `WorldMapSubsystem`.
- Enrolls `RegionTag` into `RegionSpecificGlobalWeatherActor` and `UtilitySpellPlacementVisualizer` CDOs, registers any custom `QuestRegion` into `EQuestRegion` at `PostEngineInit`, ensures a global `CellBuildingManager` for far-coordinate paks, and mounts optional `MapLayer` textures on the world map.

## File layout

Place one or more `.json` or `.jsonc` files inside your mod's `regions/` folder. Each top-level key (except `$schema` or `$`-prefixed comments) is the region's `Id`:

```jsonc
{
  "$schema": "../../../docs/schemas/regions.schema.json",
  "SkyIsle": {
    "Title": "Sky Isle",
    "Group": "Outer Isles",
    "RegionTag": "Location.Region.SkyIsle",
    "Description": "A far-flung floating archipelago beyond Ashenfall.",
    "World": "/Game/Maps/World/L_World.L_World",
    "Min": [520000, -140000],
    "Max": [600000, -60000],
    "MinZ": -20000,
    "MaxZ": 90000,
    "LandingLocation": [560000, -100000, 12500],
    "Image": "RuneSchema/mods/SkyIsles/map/sky-isle.png",
    "MapTexture": "/SkyIsles/UI/T_SkyIsle_Map.T_SkyIsle_Map",
    "Overview": true,
    "QuestRegion": "Brynmoor",
    "JournalMapRegion": "/SkyIsles/Map/DA_SkyIsle.DA_SkyIsle",
    "JournalRegionId": 42,
    "Markers": [
      {
        "Id": "SkyPad",
        "Label": "Sky Isle Waypoint",
        "Kind": "Lodestone",
        "Location": [560000, -100000, 12500]
      }
    ]
  }
}
```

## Region fields

| Field | Required | Meaning |
| --- | --- | --- |
| `Min`, `Max` | yes | Opposite world-space corners `[X, Y]` in Unreal centimetres. Each side must be 1,000 to 2,000,000 units within ±10,000,000. |
| `Title` | no | Display name shown in Helpy map tabs and region lookups (1–64 chars). Defaults to the region key (`Id`). |
| `Group` | no | Optional parent region group name (up to 64 chars). |
| `RegionTag` | no | Optional GameplayTag identifier such as `Location.Region.SkyIsle` (up to 128 chars). |
| `Description` | no | Short summary text for tooling and plugins (up to 512 chars). |
| `World` | no | World object path. Defaults to `/Game/Maps/World/L_World.L_World`. |
| `MinZ`, `MaxZ` | no | Vertical ground-search bounds. Defaults to `-90000` and `90000`. |
| `Overview` | no | `true` (default) widens Helpy's World map overview to include the region; `false` gives it only its own tab. |
| `Image` | no | Loose `.png` path relative to the UE4SS `Mods` folder for Helpy map tiles (up to 4096 × 4096, 20 MiB). |
| `MapTexture` | no | Optional cooked Unreal `UTexture2D` object path (e.g. `/MyMod/UI/T_MyMap.T_MyMap`) for in-game UMG map views. |
| `LandingLocation` | no | Optional default `[X, Y, Z]` arrival coordinates inside `[Min, Max]` and `[MinZ, MaxZ]` used by teleport mods and `MapTeleport` by `Region`. |
| `TeleportTargetName` | no | Optional native `TeleportationTarget` `FName` associated with this region. |
| `QuestRegion` | no | Optional `EQuestRegion` name mapped when a `/quests` entry sets `"Region"` to this region's `Id`. Custom names not yet in `/Script/Dominion.EQuestRegion` are automatically appended before `MAX` (up to the 255-byte enum limit). |
| `JournalMapRegion` | no | Optional cooked `MapRegion` DataAsset path auto-filled when a `/journal` or `/lore` `UnlockCondition` references this region. |
| `JournalRegionId` | no | Optional integer `RegionID` auto-filled when a `/journal` or `/lore` `UnlockCondition` references this region. |
| `RegionId` | no | Requested discovery bit (1–63). Omit to allocate automatically. Active native IDs take priority. If an official region takes a pin, the bridge logs the replacement when space remains. Saved bits and journal conditions stay unchanged. |
| `PowerLevel` | no | Optional integer (`0..999`, default `1`) written to native `MapRegion.PowerLevel`. |
| `SpawnNativeRegion` | no | `true` (default) spawns a transient local `/Script/Dominion.MapRegion` actor with a closed negative-signed-area `BoundarySpline` in the matching gameplay world so entering the region triggers the native `RevealedMapFogComponent` region-name banner and sets `MapRegionTag` (`Location.Region.*`). |
| `ShowBanner` | no | `true` (default) displays the native region-name banner when entering the region. Set `false` for silent sub-zones. |
| `BannerOnEveryEntry` | no | `false` (default) follows vanilla first-discovery behavior. Set `true` to clear this custom region's reveal bit and banner cooldown after leaving so the native region-name banner appears on every visit. |
| `BannerCooldownSeconds` | no | Optional delay in seconds (`0..86400`, default `0`) after leaving a `BannerOnEveryEntry` region before re-arming its banner. |
| `EnableFarSystems` | no | `true` (default) automatically enrolls custom regions into universal far-region native systems (dynamic AI NavMesh, Weather table enrollment, Utility Magic placement, global building cell / follower support, and sublevel load ground-safety). |
| `WeatherTag` | no | Optional vanilla `GameplayTag` (such as `Location.Region.Brynmoor.Swamp`) selecting which `RegionSpecificGlobalWeatherActor` entry to enroll this region's `RegionTag` into. Defaults to `Weathers[0]`. |
| `WeatherType` | no | Optional `EWeatherType` name matched against a loaded regional weather entry. Ashenfall ships a static `Rain_LightningStorm` entry for Ghornfell Highlands and a static `Sunny` entry for Fellhollow. |
| `RegionBridge` | no | Optional per-region `RuneSchema.RegionBridge` override object (`NavMesh`: `Enabled`, `BoundsMode` `playerFollowing`/`regionBounds`, `GenRadiusCm`, `RemRadiusCm`, `HysteresisM`; `Weather`: `Enabled`, `Profile`, `FallbackWeatherTag`; `UtilityMagic`: `Enabled`; `GroundSafety`: `Enabled`, `TraceUpCm`, `TraceDownCm`; `EventOverlap`: `Enabled`; `AllowBuilding`). |
| `MapLayer` | no | Optional stackable, transparent, coordinate-aligned native map layer (`Texture` inside `/Game/Mods/<YourMod>/`, optional `Min`/`Max` `[X, Y]`, optional `Order` `-1000..1000`). Keeps `T_WorldMap_Landmass` and its calibration untouched. |
| `$MainlandAttachment` | no | Opt in to an owned cooked Ashenfall level with an exact world-space origin and optional `Layer` (recommended) or legacy `Atlas` texture. See below. |
| `Polygon` | no | Optional array of 3–256 `[X, Y]` points defining the closed `BoundarySpline` shape (automatically normalized to vanilla's negative 2D signed-area winding). If omitted, the 4 corners of `Min`/`Max` are used. |
| `Markers` | no | Optional array of map markers (`Id`, `Location` `[X, Y]` or `[X, Y, Z]`, optional `Label`, `Kind`, `World`). Markers inherit the region's `World` when omitted. |

## Native `/Script/Dominion.MapRegion`, event-driven overlap & far-region systems

When `SpawnNativeRegion` is `true` (the default), RuneSchema spawns a transient, non-replicated (`bSkipSpudStore = true`) `/Script/Dominion.MapRegion` actor in the matching gameplay world (on both client and server) configured before `BeginPlay`:

- `RegionName` is set from `Title` (shown by the native region-entry banner).
- `MapRegionTag` is set from `RegionTag` (defaulting to `Location.Region.<Id>`).
- `BoundarySpline` is populated with `Polygon` (or the 4 corners of `Min`/`Max`) as a closed linear spline normalized to vanilla's negative 2D signed-area winding in local space relative to the region center/Z and verified in world space after `FinishSpawningActor`.
- `RegionID` and `PowerLevel` are populated before registration with `/Script/Dominion.WorldMapSubsystem` (`MapRegions` set membership is also verified directly).
- **Terrain prefetch** uses the bundled transient approach volume. Overlap requests only terrain and does not announce region entry, trigger a banner or change the region boundary. Advanced logging records deferral and the event that requested loading. The volume is removed after the request succeeds or the world changes.
- **Universal far-region native systems (`EnableFarSystems: true`)**:
  - **AI Navigation / Dynamic NavMesh & Followers**: On server authority, locks `ARecastNavMesh.bFixedTilePoolSize = true` before enabling `UNavigationSystemV1.bGenerateNavigationOnlyAroundNavigationInvokers = true` (64 tile jobs), registers all players as invokers (`200 m / 300 m` mainland, `95 m / 125 m` far), maintains a transient `ANavMeshBoundsVolume` per far player (`45 m` hysteresis), and ensures a global `CellBuildingManager` + far-region building allowance so AI pathfinding, spawners, and followers (`UFollowerComponent::ToggleFollower`) work natively at any distance.
  - **Weather** uses the selected loaded entry. `WeatherTag` takes precedence, followed by an explicit profile/type and any `FallbackWeatherTag`. With no override, the stock default is used. An unavailable explicit override leaves weather unenrolled. A region using a native fallback tag borrows its existing profile without adding that vanilla tag to another profile.
  - **Utility Magic**: Enrolls each custom region's `RegionTag` into `PermittedLocationTagsForPlacement` across all `UtilitySpellPlacementVisualizer` subclasses (both loaded CDOs and lazily-spawned visualizers, including `SpellPlacementVisualizer_BuildStructure` and custom mod visualizers) so spells like *Summon Shelter*, *Divine Rock*, and *Pile 'Em Up* validate natively.
  - **Sublevel Load Ground-Safety**: Monitors local players spawning into streamed far regions and snaps floor-penetrating `MOVE_Falling` pawns safely onto the surface below via downward `LineTraceSingle`.
- Live edits in `/regions` cleanly unregister from `WorldMapSubsystem.MapRegions`, destroy, and re-spawn the transient `MapRegion` and bridge volume actors without touching save files.

## Ashenfall extensions

A region on `/Game/Maps/World/L_World.L_World` can opt into streaming a non-World-Partition cooked level of its own. The `Level` package must be inside `/Game/Mods/<region owner>/`. `Origin` is the XYZ translation in Unreal centimetres. Keep the same cooked mod on the host and clients. Each accepted package request is deduplicated for the Ashenfall session. Package, placement and atlas changes take effect on re-entry.

```json
"$MainlandAttachment": {
  "Level": "/Game/Mods/MyExtension/Map/L_Extension",
  "Origin": [397071, 94768, 0],
  "Layer": {
    "Texture": "/Game/Mods/MyExtension/Map/T_ExtensionLayer.T_ExtensionLayer",
    "Min": [350000, 40000],
    "Max": [450000, 140000],
    "Order": 10
  }
}
```

Use `Layer` or top-level `MapLayer` for a transparent, north-up Texture2D. RuneSchema draws it inside the background canvas of the native world map and NativeMinimap. Each view projects the same Unreal world bounds independently. The stock landmass remains the base map. Layers draw in `Order` and then by owner/ID.

The full map expands its drag limits to include the `Min` and `Max` of every active layer in the current world. Use world coordinates in centimetres. Widely separated layers leave open sea between them. RegionBridge restores the original limits when it removes the canvas. NativeMinimap keeps its own view. In Helpy, select distant regions from the zone dropdown.

Helpy reads the cooked layer and uses `Image` as a loose PNG fallback. Keep both aligned to the same `Min` and `Max` bounds. Legacy `Atlas` remains mutually exclusive with `Layer` and `MapLayer`.

### Align map pins when cooking a region

Author the texture, terrain collision and fixed landmark locations in the region project. Use the full image rectangle for the layer, including any ocean margin. Keep the coastline polygon separate. Add the level translation once when exporting local positions to world centimetres. The top left is `Min`, with positive X to the right and positive Y down. For a landmark at world coordinates `(x, y)`, the corresponding normalized image position is

```text
u = (x - Min.X) / (Max.X - Min.X)
v = (y - Min.Y) / (Max.Y - Min.Y)
```

Before cooking, check the image against at least three non-collinear landmarks, including one near an edge. Export landmark positions in world space. Leave player icons and user-created pins to the game. The client uses the active camera and the widget's `bIsCircular` setting, just like native pins. Keep the exported image independent of the player's window shape and zoom level. RegionBridge projects the image corners directly for a north-up full map and keeps the rotating view for the minimap.

For a live check, place a pin on a recognizable landmark, then pan and zoom while keeping the pin away from the screen edge. Compare the pin after releasing the mouse. The limited `Map projection` entries in `RuneSchema.log` report whether the direct projection was accepted and how far the corners differed from the previous estimate, in fractions of the viewport. Those values measure the artwork projection only.

### Several islands in one cooked level

Declare the level and its `Layer` once under `$MainlandAttachment`. Give every island the same nonempty `Group`, mod owner and world. Set the layer bounds to enclose each island's entire rectangle. Each additional native region needs its own bounds and can supply a polygon and height range. Leave its attachment and map layer unset. If two attachments match the same island, RuneSchema skips the ambiguous association.

Entering or travelling to a member island can request the shared level. On a saved-character load, the island polygon and height range determine whether to apply the ground checks. Open water between polygons stays outside those checks.

Cook walkable collision that blocks the player. A visible texture or loaded level alone cannot establish footing. If the entry traces miss after the game reports readiness, RuneSchema can ask the character movement component for a fresh walkable floor. Three stable observations release RuneSchema's own hold.

## Cross-loader integration

- **Journal & Lore (`/journal`, `/lore`)**: `UnlockCondition` accepts `"Region": "SkyIsles/SkyIsle"` (or an unambiguous bare `Id`, `RegionTag`, or `Title`). RuneSchema resolves the registered region and fills `MapRegion` (from `JournalMapRegion`) and `RegionID` (from `JournalRegionId`) when not explicitly overridden.
- **Quests (`/quests`)**: When `"Region"` matches a registered region that defines `QuestRegion`, RuneSchema automatically expands `/Script/Dominion.EQuestRegion` if needed and maps it to that enum value.
- **Helpy World → Map & `MapTeleport`**: Helpy scans `mods/<Mod>/regions/*.json(c)` directly (even before a world loads) and merges live `MapRegistry` snapshots once in-game. Modded regions appear in the top map tabs and grouped by `Group` in **Choose a zone**, with custom `Polygon` outlines, marker labels, metadata, and a one-click **Travel to \<Region\>** button using `LandingLocation`. `MapTeleport` requests can also pass `"Region"` instead of raw `TargetLocation`.
- **Lua & Plugins (`RuneSchemaMap`)**: Any UE4SS Lua mod can query regions via `RuneSchemaMap.Read()`, `RuneSchemaMap.FindRegion(query, world)`, and `RuneSchemaMap.RegionAt(x, y, world)`. See [World map additions](../../MAP-REGISTRY.md).

## Schema

Published structural schema: [regions.schema.json](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/docs/schemas/regions.schema.json).
