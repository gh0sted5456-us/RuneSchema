# Creating Custom Regions, Map Extensions & Far-Region Systems (`regions` How-To)

This walkthrough shows how to define a custom world region in JSON/JSONC, display it in Helpy's map and Dragonwilds' native region banner, keep AI navigation, followers, weather, building, and UtilityMagic working far beyond the vanilla mainland, and optionally stream a cooked custom island level.

---

## Mod Folder Layout

Place one or more `.json` / `.jsonc` files inside your mod's `regions/` folder:

```text
RuneSchema/
  mods/
    SkyIsles/
      regions/
        10-sky-isle.jsonc
      map/
        sky-isle.png            # Optional loose PNG tile for Helpy map tab
      paks/                     # Optional: only for cooked levels/atlases
        SkyIsles_P.pak
```

- **When it loads:** `PostEngineInit` (before `journal`, `lore`, `quests`, and `spawns`, so those loaders can reference your region ID immediately).
- **Live reload supported:** Editing `regions/*.json(c)` refreshes `MapRegistry` and re-spawns transient native `MapRegion` actors without restarting.

---

## Walkthrough 1: Declare a Custom Region (JSON Only)

Create `RuneSchema/mods/SkyIsles/regions/10-sky-isle.jsonc`:

```jsonc
{
  "$schema": "../../../docs/schemas/regions.schema.json",
  "SkyIsle": {
    "Title": "Sky Isle",
    "Group": "Outer Isles",
    "RegionTag": "Location.Region.SkyIsle",
    "Description": "A floating archipelago high above Ashenfall.",
    "World": "/Game/Maps/World/L_World.L_World",
    "Min": [520000, -140000],
    "Max": [600000, -60000],
    "MinZ": -20000,
    "MaxZ": 90000,
    "LandingLocation": [560000, -100000, 12500],
    "Image": "RuneSchema/mods/SkyIsles/map/sky-isle.png",
    "Overview": true,
    "PowerLevel": 4,
    "ShowBanner": true,
    "BannerOnEveryEntry": true,
    "BannerCooldownSeconds": 15,
    "WeatherTag": "Location.Region.Brynmoor.Swamp",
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

### What happens automatically

- **Helpy World Map:** Adds a **Sky Isle** map tab, widens the overview bounds (`Overview: true`), renders your PNG tile + markers, and supports `MapTeleport` to `LandingLocation`.
- **Native Region Banner & Tag:** Spawns a transient `/Script/Dominion.MapRegion` with a closed `BoundarySpline` (or custom `Polygon` of 3–256 `[X, Y]` points) and registers it with `WorldMapSubsystem` using an auto-allocated fog bit (`RegionId`) so vanilla regions never collide.
- **Event-Driven Entry/Exit:** With the bundled `RuneSchema.RegionBridge` plugin active, overlap triggers fire `RS_OnRegionEntered` / `RS_OnRegionExited` with zero polling overhead on the mainland.

---

## Walkthrough 2: Tuning Far-Region Systems (`RegionBridge`)

By default (`"EnableFarSystems": true`), RuneSchema automatically enrolls your custom region into:

1. **Dynamic AI NavMesh & Followers:** Server-side `UNavigationSystemV1` invokers + transient `ANavMeshBoundsVolume` around far players so AI, spawners, and followers pathfind normally at any coordinate.
2. **Weather:** Enrolls `RegionTag` into the selected `WeatherTag` or `WeatherType` profile on `RegionSpecificGlobalWeatherActor`.
3. **UtilityMagic Placement:** Enrolls `RegionTag` into `PermittedLocationTagsForPlacement` on **all** `UtilitySpellPlacementVisualizer` subclasses (vanilla *Summon Shelter*, *Divine Rock*, *Pile 'Em Up*, and custom mod placement visualizers).
4. **Ground Safety:** Catches players falling through late-streaming sublevel floors and snaps them cleanly onto the terrain surface.

Override any individual subsystem per region with a `RegionBridge` block:

```jsonc
"RegionBridge": {
  "NavMesh": {
    "Enabled": true,
    "BoundsMode": "playerFollowing",
    "GenRadiusCm": 9500,
    "RemRadiusCm": 12500,
    "HysteresisM": 45
  },
  "Weather": {
    "Enabled": true,
    "FallbackWeatherTag": "Location.Region.Brynmoor"
  },
  "UtilityMagic": { "Enabled": true },
  "GroundSafety": { "Enabled": true, "TraceUpCm": 2500, "TraceDownCm": 50000 },
  "AllowBuilding": true
}
```

---

## Walkthrough 3: Stream a Cooked Island Level (`$MainlandAttachment`)

To stream a non-World-Partition cooked level from your mod's PAK into Ashenfall at a specific `[X, Y, Z]` origin (and optionally swap the in-game map atlas):

```jsonc
"$MainlandAttachment": {
  "Level": "/Game/Mods/SkyIsles/Map/L_SkyIsle",
  "Origin": [520000, -140000, 0],
  "Layer": {
    "Texture": "/Game/Mods/SkyIsles/Map/T_SkyIsleLayer.T_SkyIsleLayer",
    "Min": [520000, -140000],
    "Max": [600000, -60000],
    "Order": 0
  }
}
```

- Keep the exact same cooked PAK on both host and all connecting clients.
- `Level` and `Layer.Texture` must live under `/Game/Mods/<YourMod>/`.
- `Layer` (or top-level `MapLayer`) registers a stackable, transparent landmass tile on the native map while keeping stock `T_WorldMap_Landmass` intact so multiple world mods coexist cleanly. Legacy full-atlas `Atlas` remains supported when needed.

---

## Walkthrough 4: Reference Your Region Across Other Loaders

Once declared in `regions/*.jsonc`, use your region's `Id` cleanly everywhere else:

- **Quests (`/quests`):** Set `"Region": "SkyIsle"` (or set `"QuestRegion"` in the region definition — custom names are appended automatically to `/Script/Dominion.EQuestRegion`).
- **Journal & Lore (`/journal`, `/lore`):** Reference your region in `UnlockCondition` using `JournalMapRegion` / `JournalRegionId`.
- **Lua & Plugins:** Query or extend areas dynamically via `RuneSchemaMap` (Lua) or `MapRegistry` (native plugins) — see [World map additions](../experimental/MAP-REGISTRY.md).

---

## Testing Checklist

1. Enable `[loaderLogging] regions = true` in `settings.ini` to confirm region registration, `RegionID` bit allocation, and `RegionBridge` enrollment.
2. Teleport to `LandingLocation` from Helpy's World map tab and verify:
   - Native region-name banner appears on entry.
   - AI spawns and followers pathfind normally.
   - UtilityMagic placement spells (e.g., *Summon Shelter*) validate as green on terrain.
   - Saving and reloading inside the custom region lands cleanly on the surface without stalling the loading screen fade.
