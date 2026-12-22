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

### Cooked weather profiles

Starting with RuneSchema 1.0.5, you can give a region its own
dynamic weather. Register a unique `Location.Region.*` gameplay tag for the
region and cook the referenced `UDynamicWeatherProfile` assets with the mod.
RegionBridge also preserves the tags of regional weather actors placed in
the cooked level.

For a single asset, use `WeatherProfileAsset` on the area. To configure an
alternative, put both object paths in the area's `RegionBridge` block.

```json
{
  "Weather": {
    "Enabled": true,
    "ProfileAsset": "/Game/Mods/MyMod/Weather/DA_Coast.DA_Coast",
    "AlternativeProfileAsset": "/Game/Mods/MyMod/Weather/DA_Storm.DA_Storm",
    "AlternativeChance": 0.35,
    "AlternativeMinDay": 3
  }
}
```

`AlternativeChance` ranges from 0 to 1. `AlternativeMinDay` is a whole
number from 0 to 100000. Omit all three alternative fields to use only
the primary asset.

To reuse game weather, choose a registered `WeatherTag` or set
`RegionBridge.Weather.Profile` to `dynamic`, `clear`, `sunny`, `overcast`,
`cloudy`, `rain_light`, `rain`, `rain_heavy`, `rain_storm`, `storm`,
`lightning`, `fog` or `sandstorm`. The parser rejects `snow`. Matching
dynamic profiles uses the authored weights, so a change in the current
weather does not change the match.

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
- `Level` must live under `/Game/Mods/<YourMod>/`.
- Omit `Atlas` to keep the vanilla in-game map texture while still showing your `Image` tile in Helpy.

---

## Walkthrough 4: Reference Your Region Across Other Loaders

Once declared in `regions/*.jsonc`, use your region's `Id` cleanly everywhere else:

- **Quests (`/quests`):** Set `"Region": "SkyIsle"` (or set `"QuestRegion"` in the region definition — custom names are appended automatically to `/Script/Dominion.EQuestRegion`).
- **Journal & Lore (`/journal`, `/lore`):** Reference your region in `UnlockCondition` using `JournalMapRegion` / `JournalRegionId`.
- **Lua & Plugins:** Query or extend areas dynamically via `RuneSchemaMap` (Lua) or `MapRegistry` (native plugins) — see [World map additions](../MAP-REGISTRY.md).

---

## Custom landings on dedicated servers

RuneSchema 1.0.6 checks each registered destination independently. Keep the core, RegionBridge and Helpy on the same build.

### Add a landing

1. Give each region its own ID within its mod. Define a finite
   `LandingLocation` in Unreal centimetres inside its horizontal and vertical
   bounds. Pick a spot with walkable ground, room to stand and a local path.
2. For an independent land mass, declare its cooked terrain in
   `$MainlandAttachment.Level` or `$MainlandAttachment.Levels`. Each listed
   package must load and become visible.
3. For several islands on one level, declare the terrain once. Give the
   root an attachment layer whose bounds contain the other regions. Use the
   same mod owner, world and nonempty `Group`. Each sibling needs
   `SpawnNativeRegion` enabled and no attachment or map layer of its own.
   A sibling matching two terrain roots is ambiguous and blocks confirmation.

A terrain root can serve other landings without declaring a landing of its own.
Map-only entries and regions without a landing are skipped. Check the reported
total against your intended number of destinations. The check cannot detect
an omitted region definition.

### Check the server log

Look for `[ISLES][CHECKING]` followed by the registered landing count.
The server checks one site per timer callback. It verifies loaded terrain,
floor collision, capsule clearance, navigation projection and a short path.
Each site must pass twice at least 750 ms apart. A failed probe resets that
site. Losing a shared level invalidates all its dependent sites. Registration
changes trigger a new check while startup is active.

`[ISLES][READY]` reports the number that passed. Startup checks end after
success or a 150-second timeout. Normal server advertising and login timing
remain under game control. The optional Outer Isles launcher still requires
its original terrain package before receiving a signal.

### Capacity and weather

The registry and creature visit tracking support up to 256
areas across all mods. The registry message must still fit the 16 MiB
plugin limit. The game has 64 native discovery bits shared with official
regions. Extra terrain does not create extra discovery bits or increase the
navigation tile pool.

For a fixed sunny region, use `WeatherType` set to `Sunny` and
`RegionBridge.Weather.Profile` set to `sunny`. Give the region a unique
`Location.Region.*` tag. Omit `WeatherTag`, `FallbackWeatherTag` and
dynamic profile assets for this override. The game still controls time of day.

## Testing Checklist

1. Enable `[loaderLogging] regions = true` in `settings.ini` to confirm region registration, `RegionID` bit allocation, and `RegionBridge` enrollment.
2. Teleport to `LandingLocation` from Helpy's World map tab and verify:
   - Native region-name banner appears on entry.
   - AI spawns and followers pathfind normally.
   - UtilityMagic placement spells (e.g., *Summon Shelter*) validate as green on terrain.
   - Saving and reloading inside the custom region lands cleanly on the surface without stalling the loading screen fade.

## Saved island arrivals

These recovery changes require RuneSchema 1.0.5 or newer.
Occupied islands take priority over background loading. Helpy checks that
the custom levels covering the requested destination are visible before
probing for a landing. The arrival check waits for native travel to finish
before testing the character's position.

### Automatic recovery on custom terrain

During initial loading, RegionBridge checks character positions and requests
nearby terrain before registering the map and weather.

If terrain loads around a character, the host or standalone game can lift
the character vertically. The automatic check covers embedded floors up to
180 cm above the feet, with an allowance for the capsule on a slope.
Full-width and narrow centre sweeps must identify the same stable,
walkable surface over three observations at least 200 ms apart. A floor in the requested streamed level can qualify once its collision is
loaded and the level is set to become visible. A loaded building floor can
also qualify after the configured grace period. The final check confirms that the character still overlaps
that surface and has room to stand.

A successful correction leaves 3 cm of clearance. RuneSchema checks the
resulting position and releases its own entry hold. Normal game saving
can persist the new position. No save file edits or region recooks are needed.

## Reset Ground Position

If your feet are still stuck in a floor, open the pause menu with **Esc**
and press **Z** once. The prompt appears beside the other position controls.
Resume to check movement. The game's **hold X** action remains available.

Z can lift your character in place on the mainland or on a custom island.
It requires an actual capsule overlap and a stable, walkable floor at most
64 cm above your feet along the centre line. A line trace and two capsule
sweeps must agree on the same surface, accounting for slope. The correction
leaves 3 cm above the highest measured contact and preserves horizontal
position and facing. If standing room is blocked or collision is unavailable,
wait for terrain to load before retrying.

In multiplayer, the host also needs this build. The client asks the host
to check its own character and supplies no coordinates. The request message
confirms dispatch only. The host measures and applies any correction.
The action shares the two-second movement recovery cooldown. It never
releases other movement locks or changes Helpy teleport permissions.

### Verify the result

Return to the main menu and reload a character saved on the island. Check
walking, inventory and Esc before teleporting. Look in `RuneSchema.log` for
the following messages under `[CUSTOM-ENTRY]`.

- `Stable embedded floor` records the measured rise, probe height and whether the host moved the character.
- `[SEATED]` with `confirmed=true` records a verified correction.
- `Saved floor readback` samples movement and collision once, about half a
  second after release. On level ground, look for `mode=1`, `hit=true` and
  `overlap=false`. If the probe misses, ignore the gap value. This check
  cannot move the player or renew the hold.
- `Visible RegionBridge floor confirmed` confirms support after a shallow retry.

If movement stays blocked, include the relevant messages, any `Waiting` and
`Terrain check expired` lines, and the mounted level name in the report.
