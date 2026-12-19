---
channel: experimental
promote_to: WORLDBUILDER-MAP-EXPORT.md
---

# WorldBuilder map export for RuneSchema and Helpy

> **Experimental 1.0.3**. The cooked data path has passed an offline replay. First capture and live gameplay still need verification in a clean install.

**Cook the map texture and region metadata into the package.** Outer Isles needs one shared level, one calibrated Texture2D and one configuration DataTable containing nine region rows. Give each island its own discovery polygon and landing. Helpy frames the selected island from that shared background. The live map path should work without installed PNGs, per-island tiles or loose region definitions.

## WorldBuilder cook recipe

In the source world, merge this setting into the existing plugin configuration. Preserve the other project settings.

```json
{
  "plugins": {
    "runeSchema": {
      "enabled": true,
      "exportFormat": "cookedPak"
    }
  }
}
```

1. Keep the full raster, calibration and region definitions in the WorldBuilder authoring project. The Glade authoring path checks the original `Image` value and reads `runeschema/map.png` during generation. Retain those build inputs. Use the existing native map layer path for the shared level. Choosing cooked settings alone does not create a texture.
2. Cook the shared `T_RegionMap` as an owned Texture2D. Use the path returned by the current cook. With a shared survey, write the full survey footprint into the root `$MainlandAttachment.Layer` **after** creating the layer and **before** serializing rows. The generic layer builder initially copies the root region bounds, which only cover Forgotten Glade. Outer Isles needs the larger rectangle below.
3. Use WorldBuilder's `bridge/runeschema_transport.py` helpers `config_rows`, `config_table_path`, `author_table` and `record_delivery`. The Glade path calls these in `bridge/glade/author_world.py`. Cook the UDataTable with row struct `/Script/GameplayTags.GameplayTagTableRow`. Include the Meta row, all region rows and the project's existing spawn and patch rows. Each region row's `DevComment` is a JSON **string** containing that single region's object. Preserve the complete polygon, landing and group. A separate `RegionBridge_<id>` row can supply optional bridge settings.
4. Include the level, texture, table and referenced assets in the cook package list. Texture object paths embedded in strings need explicit cook inclusion. Ship the matched package files and required mod metadata. Keep one installed `mod.json` at the normal mod root with the generated `cookedConfigTable` object path. RuneSchema discovers this pointer on disk. A completely manifest-free package is outside the current loader contract.
5. Verify the **cooked** rows after export. The runtime reads `Tag` and `DevComment` from the mounted table. Reject the candidate if the cooker stripped or truncated the payload. Keep the source receipt in the authoring workspace. For the cooked-only acceptance test, use a clean isolated layout without loose region JSON, PNG tiles, cached mod images or earlier package versions.

Example table mapping for Wispfen

| DataTable field | Value |
| --- | --- |
| Name | `Region_OuterIslesWispfen` |
| Tag (FName) | `RuneSchema.Config.Region.OuterIslesWispfen` |
| DevComment (FString) | JSON-serialized body of `OuterIslesWispfen` below, including its full exported polygon |

The generated manifest field follows this pattern. Replace the job and world identifiers with the actual output of `record_delivery`.

```json
{
  "cookedConfigTable": "/Game/Mods/OuterIsles/RuneSchema/<job>/DT_<worldId>_RuneSchemaConfig.DT_<worldId>_RuneSchemaConfig"
}
```

## How Helpy gets the cooked map

- RuneSchema loads the table on the game side, applies the regions document and publishes `Registered.Revision`, `Registered.Areas` and `Registered.Markers`. Helpy keeps the active tab by owner and region key across refreshes.
- The game-side Helpy runtime collects the layer in the active world, renders the texture and sends `MapLayers[]` with `Texture`, `File`, `Min`, `Max`, `ZOrder` and `Priority`. The file is a runtime-generated image cache. Do not ship a machine-specific cache path. Helpy requires a running client for first capture. The dedicated server does not provide the rendered pixels.
- Selecting an island sends the registered survey key in the optional `MapLayerKey` field. RuneSchema resolves it against the active world and gives that survey priority. Members keep their own landing coordinates. The shared image uses the survey bounds even when the viewer is zoomed to one member.
- For a cooked-only pack, omit `Image` when there is no corresponding PNG. With the client in-world, select an island and check `RuneSchema.log` for `[HELPY][MAP] Cooked layer ready` and the current texture path. A `Capture deferred` entry includes the reason for a failed capture. A successful in-game map attachment alone does not confirm that Helpy received pixels.
- Native backgrounds can also supply a `Projection`. Native region splines arrive separately as `LiveRegions`. Helpy samples long splines, so use full authored polygons for registration and avoid recomputing the image extent from sampled vertices.
- Keep the texture object path versioned when the pixels change. The capture cache keys on that path. Match the same cooked payload on client and server, and verify that the client has the texture package.

## How Dragonwilds supplies the mainland

The inspected Dragonwilds build separates background artwork from discovery. These are the relevant game objects and their equivalents in the exporter.

| Native source | What Helpy needs | WorldBuilder output |
| --- | --- | --- |
| `AMapBackground.BackgroundLevels[].BackgroundTexture` | Image for the current map and floor. The mainland reference is `/Game/Art/UI/Map/T_WorldMap_Landmass.T_WorldMap_Landmass`. | One owned cooked Texture2D in `$MainlandAttachment.Layer.Texture` and an optional authoring PNG reference in the root row's `Image`. |
| `AMapAreaBase.AreaBounds` and `AMapBackground.CaptureComponent2D` | World centre, scaled box extent, camera right and up. These establish the image footprint and orientation. | Export an axis-aligned raster with `Layer.Min` and `Layer.Max` covering the **entire image**, including sea and padding. Bake rotation into the pixels for this format. |
| `AMapRegion.BoundarySpline` | Discovery footprint in world space, independent of image bounds. | Ordered world-space XY vertices in each row's `Polygon`, and the tight XY `Min` and `Max` of those vertices. |
| `AMapRegion.RegionName`, `MapRegionTag`, `RegionID`, `PowerLevel` | Labels, tag, discovery and gameplay metadata. | `Title`, `RegionTag`, optional `RegionId`, `PowerLevel`. Keep the mod owner and region key stable even if discovery slots move. |
| Authored travel point | A known ground position for the named travel button. | A tested `LandingLocation` in XYZ centimetres on each island, inside its polygon and height range. |

The authoring PNG, group names, sidecars and landing fields are RuneSchema/Helpy conventions. Native background levels can describe different vertical floors. Do not use a floor index to identify an island. RegionBridge adds the cooked artwork to the game canvases. Helpy can also read the authored calibration when no native background actor exists for that overlay.

## Source files and ownership

The paths below describe the authoring documents and optional loose development layout relative to `ue4ss/Mods/RuneSchema/mods/OuterIsles/`. Production reads the cooked table and texture. Keep independent gameplay, licensing and manifest files that are required by the mod.

- `regions/GladeArchipelago.regions.jsonc` contains a top-level object keyed by stable region IDs. Each row includes the same `World` and `Group` for this archipelago.
- The optional Helpy fallback `map/GladeArchipelago.png` reproduces the full cooked texture, with identical edges and orientation. The loose image path in the row is relative to `ue4ss/Mods/`. Helpy's desktop decoder accepts at most 4096 × 4096 pixels and 20 MiB. Use the mod's normal cooked package for the level and texture.
- Declare the shared level and layer once on the root row. Other islands omit their own layer and image when borrowing the root artwork. Each keeps its own `Title`, `Polygon`, bounds, tags, markers and landing. Use `"Overview": false` to keep external zones in the dropdown.
- The root layer must enclose every member's XY bounds. Helpy resolves a unique enclosing layer by **owner, group and world**. Use distinct groups if two atlases overlap. A member with its own image or layer takes precedence. Never repeat the full overview image on uncalibrated island rows because that stretches it into each island's rectangle.

## Worked example from Outer Isles

These excerpts show the fields relevant to calibration. Keep the full exported polygons, gameplay fields and any existing tags in the actual definitions. Substitute the cooked texture path from the current cook.

```json
{
  "GladeArchipelago": {
    "Title": "Forgotten Glade",
    "World": "/Game/Maps/World/L_World.L_World",
    "Group": "The Outer Isles",
    "Overview": false,
    "Min": [917506.49, -1914056.73],
    "Max": [1217419.17, -1747677.83],
    "MinZ": -11500,
    "MaxZ": 46500,
    "LandingLocation": [1076700, -1815100, -135.051],
    "Image": "RuneSchema/mods/OuterIsles/map/GladeArchipelago.png",
    "$MainlandAttachment": {
      "Level": "/Game/Mods/OuterIsles/World/L_GladeArchipelago",
      "Origin": [1080000, -1800000, 0],
      "Layer": {
        "Texture": "/Game/Mods/OuterIsles/RuneSchema/WB_20261216_111134_b38db600/T_RegionMap.T_RegionMap",
        "Min": [675000, -2392687.5],
        "Max": [1485000, -1537187.5],
        "Order": 1
      }
    }
  },
  "OuterIslesWispfen": {
    "Title": "Wispfen",
    "World": "/Game/Maps/World/L_World.L_World",
    "Group": "The Outer Isles",
    "RegionTag": "Location.Region.OuterIsles.Wispfen",
    "Overview": false,
    "Min": [990942.39, -2024537.81],
    "Max": [1184341.63, -1903549.76],
    "MinZ": -11500,
    "MaxZ": 46500,
    "LandingLocation": [1087593.75, -1958253.90625, -6512]
  }
}
```

### Image alignment and input

Use final Unreal world centimetres. For Outer Isles the local raster edges are `[-405000, -592687.5]` and `[405000, 262812.5]`. Adding the level XY origin `[1080000, -1800000]` yields `[675000, -2392687.5]` and `[1485000, -1537187.5]`. Apply level translation, rotation and scale once when converting local geometry. `Origin` places the streamed level. Adding it again to exported world coordinates moves every pin.

For an axis-aligned export, the upper left is `(MinX, MinY)`. Image right is +X and image down is +Y. Use continuous image edges, with U and V in [0, 1].

```text
U = (X - Layer.MinX) / (Layer.MaxX - Layer.MinX)
V = (Y - Layer.MinY) / (Layer.MaxY - Layer.MinY)
X = Layer.MinX + U * (Layer.MaxX - Layer.MinX)
Y = Layer.MinY + V * (Layer.MaxY - Layer.MinY)
```

For native rotated backgrounds, Helpy projects the displacement from the centre onto the capture's right and up axes. U increases along right and V decreases along up. The simple equations above apply after baking the axis-aligned export.

For Wispfen the named landing is at **U 0.509375, V 0.5078125** in the shared artwork. Zoom and pan change the screen position only. The island tab clips the matching part of that image. A click in the viewport first undoes the pan, zoom and letterboxing. The resulting XY passes to the teleport request. The named button uses the authored landing, with Z as a hint for the runtime ground checks. The runtime still checks the floor even when artwork is visible.

### Optional loose preview crops

A separate crop only adds value if it has additional detail. For a satellite with no own cooked layer, put `map/OuterIslesWispfen.png` beside `map/OuterIslesWispfen.map_meta.json`. Use the exact region key as the stem. For a crop covering the exact Wispfen rectangle the sidecar is as follows.

```json
{
  "World": "/Game/Maps/World/L_World.L_World",
  "Image": "OuterIslesWispfen.png",
  "Min": [990942.39, -2024537.81],
  "Max": [1184341.63, -1903549.76]
}
```

If the crop includes padding, derive its Min/Max from the actual pixel edges using the inverse equations above. Keep the gameplay polygon unchanged. A matching sidecar supplies bounds for loose Helpy artwork. It does not create a cooked layer or level. Keep the root overview as the baseline for the native map and minimap.

## Acceptance checks

1. Check the `[cooked-config]` region count, stable keys, groups, worlds, cooked texture path and layer aspect ratio. Keep world units per pixel consistent on X and Y. Check each landing against its polygon, height range and actual walkable ground.
2. Start with a clean client cache. Join the world and open Helpy. Wait for the native background and then the shared texture. Select each satellite. The selection must stay on the same owner/key when the registry changes order. Verify one selectable entry per island, including regions whose live splines are sampled.
3. Compare the authoring raster and live texture at three landmarks. Test fit, zoom, pan, resized windows and a return from the menu. Each landmark and its pin should remain aligned.
4. Confirm the Wispfen button targets the coordinates above. Check free clicks in Sunspire and Wispfen against the exported polygons. Use a known safe landmark for each actual teleport.
5. Test solo and a dedicated join separately. Compare the client’s terrain visibility message, the server’s travel result and the actual terrain. A successful server teleport alone cannot verify the client map or floor.

## Validation status

The existing Outer Isles installation used loose definitions alongside cooked artwork. A local replay serialized the nine installed row bodies into the cooked row format with all `Image` fields removed. RuneSchema's table parser, registry serialization, Helpy area deserialization and atlas projection resolved one owned texture and passed 54 coordinate checks. This verifies the data path. Actual package mounting, first texture capture and display still require an Unreal cook and a clean-client run.

## Implementation references

- [Cooked table parser](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/shared/CookedWorldConfig.h), [table discovery and loading](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/raw/src/Loader/DragonWildsMainLoader.cpp) and [registry snapshot](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/raw/include/Runtime/MapRegistry.h)

- [Native background projection](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/raw/src/Generator/NativeMapSource.cpp) and [live background and region sampling](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/raw/src/Generator/HelpyMapRuntime.cpp)
- [Region definitions](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/shared/RegionDefinitions.h) and [layer validation](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/shared/MapAreas.h)
- [Helpy atlas](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/helpy/source/include/Core/MapAtlas.h), [UI and image loading](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/source/helpy/source/include/Generator/MapPanel.h) and [map travel](../../HELPY-MAP-TRAVEL.md)
