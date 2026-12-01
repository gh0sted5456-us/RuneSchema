# WorldBuilder — RuneSchema Export Plugin (`order = 10`)

Drop-in plugin package for **AstralWorldBuilder** (`D:\Projects\AstralWorldBuilder`), authored against **RuneSchema `0.9.0.9+` (`experimental` / `RuneSchema.RegionBridge` v2)** and aligned 1:1 with AstralGate's companion plugin (`docs/astralgate-plugin-spec.md`, `order = 20`).

---

## What This Package Contains

| File | Drop-In Destination in `AstralWorldBuilder` | Purpose |
|---|---|---|
| `bridge/plugins/runeschema_plugin.py` | `bridge/plugins/runeschema_plugin.py` | Complete Python export/cook plugin (`default_settings`, `resolve_settings`, `validate`, `build_region_document`, `build_cooked_config_rows`, `cook_runeschema_config_table`, `contribute_mod_json`, `emit_candidate_files`) supporting **`"rawJson"`**, **`"cookedPak"`**, and **`"both"`**. |
| `app/src/core/plugins/runeschemaPlugin.ts` | `app/src/core/plugins/runeschemaPlugin.ts` | TypeScript settings model, validation, negative-signed-area 2D polygon helper, and `RegionBridge` serializer for the WorldBuilder desktop UI. |
| `schemas/runeschema-plugin.schema.json` | `schemas/runeschema-plugin.schema.json` (referenced by `schemas/world.schema.json` under `plugins.runeSchema`) | JSON Schema 2020-12 contract for `world.json -> plugins.runeSchema`. |
| `test_runeschema_plugin.py` | `bridge/plugins/test_runeschema_plugin.py` | Standalone unit tests (no Unreal required) covering validation, polygon winding, `RegionBridge`, `DT_<WorldId>_RuneSchemaConfig` rows, and all 3 export formats. |

---

## RuneSchema Runtime Compatibility (Already Implemented in This Repo)

RuneSchema `0.9.0.9+` (`experimental`) natively consumes **both** export modes emitted by this plugin — **no extra RuneSchema plugin DLL is required**:

1. **Raw JSON (`exportFormat: "rawJson"`):**
   - Reads `regions/<RegionId>.regions.jsonc` including all 29 validated fields (including the nested `RegionBridge` object: `NavMesh`, `Weather`, `UtilityMagic`, `GroundSafety`, `EventOverlap`, `AllowBuilding`).
   - Reads `spawns/*.json(c)` and `raw/*.json(c)`.
   - Supports live hot-reload on loose `regions/*.json(c)` edits.
2. **Cooked Pak Config (`exportFormat: "cookedPak"`):**
   - Reads `mod.json` `"cookedConfigTable"` (native UE 5.6 `UDataTable` using `/Script/GameplayTags.GameplayTagTableRow` at `/Game/Mods/<ModId>/RuneSchema/DT_<WorldId>_RuneSchemaConfig.DT_<WorldId>_RuneSchemaConfig`).
   - Parses rows `Meta` (`RuneSchema.Config.Meta`), `Region_<Id>` (`RuneSchema.Config.Region.<Id>`), `RegionBridge_<Id>` (`RuneSchema.Config.RegionBridge.<Id>`), `Spawns_*` (`RuneSchema.Config.Spawns.*`), and `RawPatch_*` (`RuneSchema.Config.RawPatch.*`).
   - Feeds regions into `DragonWildsRegionLoader`, spawns into `DragonWildsSpawnLoader`, and raw patches (such as AstralGate's `DT_AstralRealms` row) into `DragonWildsRawTableLoader`.
3. **Hybrid Override Mode (`exportFormat: "both"`):**
   - Loads `cookedConfigTable` first as the base layer, then runs loose `regions/`, `raw/`, and `spawns/` loaders so any loose file cleanly overrides matching cooked IDs.

---

## Step-by-Step Incorporation Instructions for WorldBuilder

### 1. Copy the Plugin Files into `AstralWorldBuilder`
Copy the 4 files from this folder into the matching paths inside `D:\Projects\AstralWorldBuilder`:
- `bridge/plugins/runeschema_plugin.py`
- `bridge/plugins/test_runeschema_plugin.py`
- `app/src/core/plugins/runeschemaPlugin.ts`
- `schemas/runeschema-plugin.schema.json`

Add `"runeSchema": { "$ref": "./runeschema-plugin.schema.json" }` under `properties.plugins.properties` in `schemas/world.schema.json`.

### 2. Wire `app/src/core/world.ts` and `app/src/core/regionMap.ts`
1. In `app/src/core/world.ts`, replace the narrow inline `plugins.runeSchema` type (`exportFormat?: 'rawJson'`) with `RuneSchemaPluginSettings` imported from `./plugins/runeschemaPlugin`.
2. In `app/src/core/regionMap.ts`:
   - Pass `ensureNegativeSignedArea(polygon)` when exporting `Polygon` so `AMapRegion.BoundarySpline` matches vanilla `BP_MapRegion` negative 2D signed-area winding.
   - Use `serializeRuneSchemaRegionFields(world.plugins?.runeSchema?.region, world.plugins?.runeSchema?.regionBridge)` to include `ShowBanner`, `RegionId`, `MapTexture`, `QuestRegion`, `JournalMapRegion`, `JournalRegionId`, `TeleportTargetName`, and `RegionBridge`.
3. In the desktop UI's **RuneSchema** plugin settings tab, bind:
   - Export Mode selector (`rawJson` | `cookedPak` | `both`)
   - Region identity/banner/bounds/map toggles
   - `RegionBridge` toggles & sliders (`NavMesh` enabled/boundsMode/radii/hysteresis, `Weather` enabled/syncFromWorldSky/profile/fallbackWeatherTag, `UtilityMagic`, `GroundSafety` enabled/traceUpCm/traceDownCm, `EventOverlap`, `AllowBuilding`)
   - Spawns toggles (`AI`, `Actors`, `NativeBuildings`).

### 3. Wire `bridge/author_world.py` (Cooked Pak Table Authoring)
Inside `bridge/author_world.py`, after building the level and collecting any companion-plugin payloads (such as AstralGate's `astral-realm-row.json` and `native-building-spawns.json`):

```python
from plugins import runeschema_plugin

rs_cfg = runeschema_plugin.resolve_settings(world)
cooked_pkg = runeschema_plugin.cook_runeschema_config_table(
    world,
    rs_cfg,
    level_path=level,
    extra_markers=astral_gate_markers,          # injected by AstralGate plugin (order=20)
    ai_spawns=ai_spawn_records,
    actor_spawns=actor_spawn_records,
    building_spawns=spawn_records,
    raw_patches={"AstralRealms": entry["realmTableRow"]} if "realmTableRow" in entry else None,
)
if cooked_pkg:
    owned.add(cooked_pkg)                       # included in -PACKAGE=... Cook & retoc to-zen

runeschema_plugin.contribute_mod_json(manifest, world, rs_cfg)
```

### 4. Wire `bridge/Export-World.ps1`
1. **Allow all three export formats** — update line 75 of `bridge/Export-World.ps1`:
   ```powershell
   if($world.plugins.runeSchema.exportFormat -and $world.plugins.runeSchema.exportFormat -notin @('rawJson','cookedPak','both')){
       throw 'exportFormat must be rawJson, cookedPak, or both.'
   }
   ```
2. **Candidate staging (`RuneSchemaCandidate/<ModId>/`)**:
   - In `"rawJson"` or `"both"` mode, emit `regions/<RegionId>.regions.jsonc`, `map/<RegionId>.png`, `spawns/*.json(c)`, and `raw/*.json` (via `runeschema_plugin.emit_candidate_files(...)` or the existing staging block).
   - In `"cookedPak"` mode, skip loose `regions/`, `spawns/`, and `raw/` (everything is cooked inside `<ModId>_1_P.{pak,utoc,ucas}` via `DT_<WorldId>_RuneSchemaConfig` and referenced by `mod.json`'s `"cookedConfigTable"`), while still copying `map/<RegionId>.png` if `exportMapImage` is enabled so Helpy can display the tile pre-launch.

### 5. Pairing with AstralGate Plugin (`order = 20`)
- Run `runeschema_plugin` (`order = 10`) first, then AstralGate's plugin (`order = 20`):
  - **Marker sync:** AstralGate passes its gate markers (`Kind: "AstralGate"`) into `extra_markers` when `runeschema_plugin` builds the region JSON / cooked config table.
  - **RawPatch transport:** When `exportFormat` is `"cookedPak"` or `"both"`, pass AstralGate's `DT_AstralRealms` patch object into `raw_patches={"AstralRealms": ...}` so it is cooked cleanly into `RawPatch_AstralRealms` inside `DT_<WorldId>_RuneSchemaConfig`.
  - **Isolated worlds:** When `entryMode == "isolated"`, disable the AstralGate plugin — `runeschema_plugin` produces a self-contained RuneSchema mod with zero dependency on `AstralGate`.

---

## Verification

Run the plugin's standalone Python test suite:
```powershell
python test_runeschema_plugin.py
```

In Dragonwilds (`RuneSchema 0.9.0.9+`), enable verbose logging for `regions` to confirm runtime ingestion in `RuneSchema.log`:
- Raw JSON: `Registered region '<ModId>/<RegionId>' (<Title>).`
- Cooked Pak: `[cooked-config] Loaded 1 region(s), 1 RegionBridge profile(s), ... from '/Game/Mods/<ModId>/RuneSchema/DT_<WorldId>_RuneSchemaConfig.DT_<WorldId>_RuneSchemaConfig'.`
- RegionBridge sync: `Synced N native MapRegion actor(s) in /Game/Maps/World/L_World (..., volumes=N, weather=N, utilityMagic=N, mode=event-driven, ...)`
