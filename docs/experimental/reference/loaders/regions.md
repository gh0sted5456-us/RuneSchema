---
channel: experimental
promote_to: reference/loaders/regions.md
---

!!! info "Experimental · Pre-release 1.0"
    This guide describes the experimental branch. For the current public release, see
    [stable downloads](../../../CURRENT-RELEASE.md). [Experimental overview](../../index.md).

# Regions loader (`/regions`)

The `regions` loader lets a RuneSchema mod declare custom world regions, map bounds, optional map images/textures, default teleport landing locations, markers, and cross-loader references in JSON or JSONC (`Mods/RuneSchema/mods/<YourMod>/regions/*.json(c)`).

Regions declared here load early in `PostEngineInit` (before `journal`, `lore`, `quests`, and `spawns`), populate the shared `MapRegistry` automatically, and support **live auto-reload** when edited.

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
| `RegionId` | no | Optional byte (`0..255`) written to native `MapRegion.RegionID`. Bits `0..31` map to `RevealedMapFogComponent.RevealedMapRegionsBitmap`; omitted values auto-allocate the highest unused bit in `1..31` so vanilla regions never collide. |
| `PowerLevel` | no | Optional integer (`0..999`, default `1`) written to native `MapRegion.PowerLevel`. |
| `SpawnNativeRegion` | no | `true` (default) spawns a transient local `/Script/Dominion.MapRegion` actor with a closed `BoundarySpline` in the matching gameplay world so entering the region triggers the native `RevealedMapFogComponent` region-name banner and sets `MapRegionTag` (`Location.Region.*`). |
| `BannerOnEveryEntry` | no | `false` (default) follows vanilla first-discovery behavior. Set `true` to clear this custom region's reveal bit and banner cooldown after leaving so the native region-name banner appears on every visit. |
| `BannerCooldownSeconds` | no | Optional delay in seconds (`0..86400`, default `0`) after leaving a `BannerOnEveryEntry` region before re-arming its banner. |
| `Polygon` | no | Optional array of 3–256 `[X, Y]` points defining the closed `BoundarySpline` shape. If omitted, the 4 corners of `Min`/`Max` are used. |
| `Markers` | no | Optional array of map markers (`Id`, `Location` `[X, Y]` or `[X, Y, Z]`, optional `Label`, `Kind`, `World`). Markers inherit the region's `World` when omitted. |

## Native `/Script/Dominion.MapRegion` & region-name banner

When `SpawnNativeRegion` is `true` (the default), RuneSchema spawns a transient, non-replicated `/Script/Dominion.MapRegion` actor in the matching gameplay world (on both client and server) configured before `BeginPlay`:

- `RegionName` is set from `Title` (shown by the native region-entry banner).
- `MapRegionTag` is set from `RegionTag` (defaulting to `Location.Region.<Id>`). Exact tag comparisons and `TMap<FGameplayTag, ...>` lookups work immediately; hierarchical parent-tag queries (`MatchesTag("Location.Region")`) also require the tag to exist in a loaded GameplayTag table (or reuse a vanilla `Location.Region.*` tag).
- `BoundarySpline` is populated with `Polygon` (or the 4 corners of `Min`/`Max`) as a closed linear spline in local space relative to the region center/Z and verified in world space after `FinishSpawningActor`.
- `RegionID` and `PowerLevel` are populated before registration with `/Script/Dominion.WorldMapSubsystem` (`MapRegions` set membership is also verified directly).
- For regions outside vanilla's baked mainland lookup bounds (or `RegionID >= 32`), RuneSchema detects local player entry/exit against the region bounds/polygon and dispatches the game's native `RevealedMapFogComponent:Client_OnRegionChanged`, `MapUIAPI:NotifyRegionChange`, `WorldAudioStateSubsystem` region tag sync, and `RevealedMapFogComponent:Client_OnRegionRevealed` (honoring `BannerOnEveryEntry` and `BannerCooldownSeconds`).
- Live edits in `/regions` cleanly unregister from `WorldMapSubsystem.MapRegions`, destroy, and re-spawn the transient `MapRegion` actors without touching save files.

## Cross-loader integration

- **Journal & Lore (`/journal`, `/lore`)**: `UnlockCondition` accepts `"Region": "SkyIsles/SkyIsle"` (or an unambiguous bare `Id`, `RegionTag`, or `Title`). RuneSchema resolves the registered region and fills `MapRegion` (from `JournalMapRegion`) and `RegionID` (from `JournalRegionId`) when not explicitly overridden.
- **Quests (`/quests`)**: When `"Region"` matches a registered region that defines `QuestRegion`, RuneSchema automatically expands `/Script/Dominion.EQuestRegion` if needed and maps it to that enum value.
- **Helpy World → Map & `MapTeleport`**: Helpy scans `mods/<Mod>/regions/*.json(c)` directly (even before a world loads) and merges live `MapRegistry` snapshots once in-game. Modded regions appear in the top map tabs and grouped by `Group` in **Choose a zone**, with custom `Polygon` outlines, marker labels, metadata, and a one-click **Travel to \<Region\>** button using `LandingLocation`. `MapTeleport` requests can also pass `"Region"` instead of raw `TargetLocation`.
- **Lua & Plugins (`RuneSchemaMap`)**: Any UE4SS Lua mod can query regions via `RuneSchemaMap.Read()`, `RuneSchemaMap.FindRegion(query, world)`, and `RuneSchemaMap.RegionAt(x, y, world)`. See [World map additions](../../MAP-REGISTRY.md).

## Schema

Published structural schema: [regions.schema.json](../../../schemas/regions.schema.json).
