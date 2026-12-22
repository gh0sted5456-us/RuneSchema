# World map additions

## Game regions and map updates

When an Ashenfall world is loaded, Helpy reads region names and boundary splines
from the game's live `MapRegion` actors. Those regions drive the zone picker,
hover labels and outlines; new names do not require editing the built-in atlas.
The measured atlas remains the fallback when no live region data is available.
Changing the native region list preserves a selected mod map by its owner and ID.

Map image caches are keyed by the installed game's product version and loaded
executable identity as well as the texture path. The executable identity also
works when Game Pass protects the executable's on-disk version resources. A previously imported map cannot suppress capture of the
loaded game's artwork. Native map layers retain their capture orientation, and
pending layer captures are serviced in sequence. **Refresh** requests current
regions, map layers, markers and player positions; it does not edit the world.

Live confirmation on the current Steam and Game Pass builds is still required.

A mod that adds land, such as an island beyond the edge of the vanilla map, can register it with
RuneSchema. Helpy's world map then:

- draws the area, with the mod's image if it has one;
- gives the area its own map tab;
- widens the **World map** overview so you can scroll to the area;
- shows the mod's markers;
- accepts travel and map placement inside the area.

This first version covers **Helpy's map**. The game's own map and minimap are unchanged; making
them show new areas still needs testing in game.

## Areas

An area is a rectangle in world coordinates (the same X and Y the game uses, in centimetres).

| Field | Required | Meaning |
| --- | --- | --- |
| `Id` | yes | 1-64 letters, digits, `_`, `-` or `.`. Unique within your mod. |
| `Title` | no | Tab and label text, up to 64 characters. Defaults to `Id`. |
| `Min`, `Max` | yes | Opposite corners, `[X, Y]`. Each side is 1,000 to 2,000,000 units, within ±10,000,000. |
| `Image` | no | A `.png` drawn over the whole rectangle, as a path inside the UE4SS `Mods` folder, for example `MyIslands/map/isle.png` or `RuneSchema/mods/MyIslands/map/isle.png`. Up to 4096 × 4096 pixels and 20 MiB. The image's top-left corner is at the smallest X and Y, matching the vanilla map's orientation in Helpy. |
| `World` | no | The level the area belongs to. Defaults to `/Game/Maps/World/L_World.L_World`. |
| `MinZ`, `MaxZ` | no | The height range searched for ground when travelling there. Defaults to -90000 and 90000. |
| `Overview` | no | `false` keeps a far-away area off the overview; it still gets its own tab. Defaults to `true`. |

Registering the same `Id` again replaces the area. RuneSchema 1.0.6 supports up to 256 registered areas in total. Official and custom regions share the game’s 64 discovery bits. See [custom landings](modders/custom-regions.md#custom-landings-on-dedicated-servers) for streaming and navigation checks.

## Markers

| Field | Required | Meaning |
| --- | --- | --- |
| `Id` | yes | Unique within your mod. |
| `Label` | no | Shown when you hover the marker. Defaults to `Id`. |
| `Kind` | no | A short category shown after the label, such as `Shrine`. |
| `Location` | yes | `[X, Y]` or `[X, Y, Z]`. |
| `World` | no | As for areas. |

Each mod can register up to 1024 markers (4096 in total).

## Declarative `/regions` loader

Mods can declare regions, map bounds, landing points, markers, and cross-loader references directly in JSON/JSONC under `Mods/RuneSchema/mods/<YourMod>/regions/*.json(c)` without writing Lua. Entries load at startup, support live reload, and feed this same registry. See the [Regions loader reference](reference/loaders/regions.md).

## From a UE4SS Lua mod

Every Lua mod has a `RuneSchemaMap` table. Registrations are recorded under the mod's folder name.
Each call returns `true`, or `false` and an error message.

```lua
local ok, err = RuneSchemaMap.RegisterArea({
  Id = "SkyIsle", Title = "Sky Isle",
  Min = { 420000, -200000 }, Max = { 500000, -120000 },
  Image = "SkyIsles/map/sky-isle.png",
})
if not ok then print("[SkyIsles] map area: " .. err) end

RuneSchemaMap.RegisterMarker({ Id = "Shrine", Label = "Sky shrine", Kind = "Shrine", Location = { 455000, -160000, 21000 } })
RuneSchemaMap.RegisterMarkers({ { Id = "A", Location = { 430000, -150000 } }, { Id = "B", Location = { 440000, -140000 } } })
RuneSchemaMap.RemoveMarker("A")
RuneSchemaMap.RemoveArea("SkyIsle")
RuneSchemaMap.Clear()  -- removes everything this mod registered

-- Query registered regions (from /regions JSON or Lua/plugins)
local snapshotJson = RuneSchemaMap.Read()
local foundJson = RuneSchemaMap.FindRegion("SkyIsle")        -- matches Owner/Id, RegionTag, Id, or Title
local hereJson = RuneSchemaMap.RegionAt(455000, -160000)     -- region containing (X, Y)
```

## From a RuneSchema plugin

Call the core with the `MapRegistry` action. `Owner` is your mod or plugin name.

```json
{ "Action": "MapRegistry", "Op": "RegisterArea", "Owner": "SkyIsles",
  "Body": { "Id": "SkyIsle", "Min": [420000, -200000], "Max": [500000, -120000], "Image": "SkyIsles/map/sky-isle.png" } }
```

| `Op` | `Body` |
| --- | --- |
| `RegisterArea` | an area |
| `RegisterMarker` | a marker |
| `RegisterMarkers` | an array of markers |
| `RemoveArea`, `RemoveMarker` | the `Id`, as text or `{ "Id": "..." }` |
| `Clear` | nothing; removes everything this owner registered |
| `Read` | nothing; returns `{ Revision, Areas, Markers }` |
| `FindRegion` | text or `{ "Query": "...", "World": "..." }`; resolves by `Owner/Id`, `RegionTag`, `Id`, or `Title` |
| `RegionAt` | `{ "X": ..., "Y": ..., "World": "..." }` or `{ "Location": [X, Y] }`; returns the region containing that point |

Replies are `{ "Accepted": true, ... }` or `{ "Accepted": false, "Error": "..." }`.

## Lifetime

Registrations last for the game session. Register again each time your mod starts. Helpy picks up
changes the next time it reads the map, usually within a few seconds.

## Not covered yet

- The game's own map and minimap don't yet render a custom region switcher button (designing an in-game UMG Region Map Bridge requires inspecting the native World Map widget hierarchy in game).
- Helpy's minimap still shows only the vanilla map image.
