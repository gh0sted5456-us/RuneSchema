---
channel: experimental
promote_to: modders/native-pak-guide.md
---

# Native UE5.6 Content Plugin & Pak Guide

!!! info "Experimental"
    This guide describes the experimental branch. See [stable downloads](../../CURRENT-RELEASE.md) for the public package.

> **Canonical Standard for RuneSchema Mods** — Applies uniformly to Items, Recipes, Skills, Perks, Spells, Journals, Buildings, Mounts, Regions, and RuneSchema's own cooked content packs.

---

## 1. Core Principle: Native First, Glue Second

RuneSchema is a **UE4SS runtime glue and plugin host**, not a replacement for Unreal Engine's cooker, asset registry, or gameplay systems:

- **Unreal Engine owns cooked content & discovery:** Meshes, textures, animations, DataAssets, levels, mounts, regions, and **`AssetRegistry.bin`** live natively in `<Mod>/paks/` as a standard UE5.6 Content Plugin.
- **RuneSchema owns additive cross-mod runtime glue:** Merging into shared vanilla DataTables/Blueprints, `AddTo` station/build-menu placements, `Unlock` rules, appearance/property overrides, level/region mounting, and `.bk2` movies — so multiple mods compose cleanly without overwriting each other's vanilla assets.

| Layer | Owner | Where It Lives |
|---|---|---|
| **Runtime Host & Plugin Host** (`main.dll`, `RuneSchema.RegionBridge`, `RuneSchema.ModMenu2`, etc.) | RuneSchema (UE4SS C++ Mod) | `ue4ss/Mods/RuneSchema/` |
| **Cooked Assets + `AssetRegistry.bin`** | Unreal Engine 5.6 (IoStore / Pak / `UAssetRegistry`) | `<Mod>/paks/` |
| **Additive Cross-Mod Wiring** (`AddTo`, `Unlock`, DataTable/BP merges, overrides) | RuneSchema Loaders | `<Mod>/recipes/`, `buildings/`, `mounts/`, `regions/`, `blueprints/`, `raw/`, `assets/`, `equipment/`, `skills/` |
| **Bink Movies** | RuneSchema `/movies` subloader | `<Mod>/movies/*.bk2` |

---

## 2. Standard Mod Folder Layout

```text
ue4ss/Mods/RuneSchema/mods/<ModId>/
├── mod.json                     # Mod metadata (format: 1, id: "<ModId>", name, version, author)
├── paks/
│   └── <ModId>/
│       ├── <ModId>_P.pak        # Native UE5 Content Plugin (.uplugin, AssetRegistry.bin, INIs)
│       ├── <ModId>_P.utoc       # Cooked Zen IoStore assets (if using IoStore / retoc to-zen)
│       └── <ModId>_P.ucas
├── movies/                      # Optional: .bk2 videos
├── recipes/                     # Optional: additive AddTo / Unlock rules
├── buildings/                   # Optional: additive build-menu AddTo / Unlock rules
├── mounts/                      # Optional: mount registration + appearance/stat overrides
├── regions/                     # Optional: cooked-pak region level mount + MapRegion/weather glue
├── blueprints/                  # Optional: additive Blueprint patches
├── raw/                         # Optional: additive DataTable row merges
├── assets/                      # Optional: additive asset property overrides
├── equipment/                   # Optional: equipment overrides
└── skills/                      # Optional: skill wiring
```

---

## 3. Native UE5.6 `AssetRegistry.bin` Inside `<ModId>_P.pak`

RuneSchema does **not** use a custom `AssetRegistry.bin` file scanner — `DragonWildsDataRegistrar` queries Unreal Engine's live `UAssetRegistry::GetAllAssets(assets, true)` directly.

### Exact Internal Pak Paths
- **NEVER** pack `../../../RSDragonwilds/AssetRegistry.bin` — that shadows vanilla's root `AssetRegistry.bin` and breaks the game.
- Use the standard **UE5.6 Content Plugin** layout inside `<ModId>_P.pak`:
  ```text
  ../../../RSDragonwilds/Plugins/<ModId>/<ModId>.uplugin
  ../../../RSDragonwilds/Plugins/<ModId>/AssetRegistry.bin
  ```
- Minimal `<ModId>.uplugin`:
  ```json
  {
    "FileVersion": 3,
    "Version": 1,
    "VersionName": "1.0.0",
    "FriendlyName": "<ModId>",
    "CanContainContent": true,
    "IsBetaVersion": false,
    "Installed": false
  }
  ```

### Package Roots & Auto-Discovered Classes
Once Unreal loads the plugin's `AssetRegistry.bin` into `UAssetRegistry`, RuneSchema's `DragonWildsDataRegistrar` automatically discovers and enrolls all matching mod assets **before** character-save `PersistencePruner` runs:

- **Accepted Package Roots** (matched against enabled mod folder names and `.pak` stems minus `_P`):
  - `/<ModId>/...` (standard UE plugin content root)
  - `/Game/Mods/<ModId>/...` (game-mounted mod root)
- **Auto-Discovered Persistence Classes** (exact match or `UClass::IsChildOf` subclass):
  - `ItemData`
  - `RecipeData`
  - `QuestData`
  - `JournalEntryWorldData`
  - `DominionSpellData`
  - `UtilitySpellData`
  - `HeldEquipmentEffectData`
  - `MountData`
  - `SkillData`

### Authoring `AssetRegistry.bin`
- **Unreal Editor / UAT Cook (Recommended):** Cooking the mod as a UE Content Plugin automatically generates `RSDragonwilds/Plugins/<ModId>/AssetRegistry.bin` in the exact engine version format.
- **`UAssetAPI` + `retoc to-zen` Pipelines:** `retoc to-zen` converts loose `.uasset`/`.uexp` files to Zen `.utoc`/`.ucas` but does **not** synthesize `AssetRegistry.bin`. Your pack script must generate a valid UE5.6 `FAssetRegistryState` `AssetRegistry.bin` (with accurate `PackageName`, `PackagePath`, `AssetName`, and `AssetClassPath` for each cooked asset) and pack it into `<ModId>_P.pak` alongside `<ModId>.uplugin`.

> **UE5.6 Shipping Note:** Packaged Shipping builds (`RSDragonwilds-Win64-Shipping` / `WinGDK`) read `RSDragonwilds.upluginmanifest` for built-in plugins. On first live test of a newly generated `Plugins/<ModId>/AssetRegistry.bin`, verify in `RuneSchema.log` that `UAssetRegistry` ingested the plugin's entries; if Shipping skips unmanifested `.uplugin` registries from mod paks, RuneSchema can hook native `UAssetRegistry` ingestion for mounted `Plugins/<ModId>/AssetRegistry.bin` files while keeping the exact same native format.

---

## 4. Lean Glue Contract by System

Every RuneSchema system follows the same native-content-in-pak + lean-glue rule:

- **Regions (`regions/` + `RuneSchema.RegionBridge`):**
  - **Pak provides:** Cooked streaming level (`.umap`), landscape, collision, lighting, baked `AMapRegion` actors, map textures, and placed actors.
  - **World-Partition Blending Rule (required to prevent zone-crossing freezes):**
    - Cook the region `.umap` as a **standard non-World-Partition streaming level** (`Enable World Partition = false` in World Settings — do **not** cook `UWorldPartition` or `UWorldPartitionRuntimeSpatialHash` inside a mounted sublevel).
    - Set `bIsSpatiallyLoaded = false` and `RuntimeGrid = None` on sublevel actors so `ULevelStreamingDynamic::LoadLevelInstance` streams cleanly without registering unresolvable pending cells in `L_World`'s `UWorldPartitionSubsystem` (which otherwise causes `WorldPartitionAwareComponent` to freeze the player on spawn or when crossing into adjacent mainland zones such as Temple Woods).
  - **RuneSchema glue provides:** Mounting the cooked level after `DIM_Gameplay`, auto-allocating non-colliding `RegionID`s (`1..31`), registering `AMapRegion`s + `MapLayer` with `WorldMapSubsystem`, and enrolling weather/utility-magic tags.
  - See [loaders/regions.md](../reference/loaders/regions.md).
- **Mounts (`mounts/`):**
  - **Pak provides:** Cooked `UMountDataAsset`, mount Blueprint/Pawn, skeletal mesh, AnimBP, rider/saddle sockets, and flight/movement components.
  - **RuneSchema glue provides:** `UAssetManager` enrollment (`MountDataAsset:<Name>`), Spellbook category/unlock wiring, optional `UnlockerItem` / `PlayerComponents`, and additive appearance/mesh/material/camera/stat overrides.
  - See [loaders/mounts.md](../reference/loaders/mounts.md).
- **Recipes & Buildings (`recipes/`, `buildings/`):**
  - **Pak provides:** Cooked `RecipeData`, `ItemData`, `BuildingPieceData` / `BuildingData` assets indexed in `AssetRegistry.bin`.
  - **RuneSchema glue provides:** Additive `AddTo` crafting-station / build-menu placements and persistent `Unlock` rules.
- **DataTables, Blueprints & Overrides (`raw/`, `blueprints/`, `assets/`, `equipment/`, `skills/`):**
  - **Pak provides:** Mod-owned cooked assets.
  - **RuneSchema glue provides:** Additive runtime merges/patches into shared vanilla DataTables and Blueprints so multiple mods never clobber each other.

---

## 5. Legacy Compatibility (No New Mods)

- Do **not** add `cookedRegistryShard` to `mod.json` or build new custom JSON-in-`FString` shard formats.
- Existing mods that still ship legacy `DA_RuneSchemaRegistry_<ModId>` / `DA_Registry_<ModId>` or loose `registry/*.jsonc` continue to work during migration, and can drop them once verified against native `AssetRegistry.bin`.

---

## 6. Live Verification Checklist

After building and installing `<ModId>`:

1. **Mount check:** Confirm `[PAK-MOUNT][REGISTERED][MOD:<ModId>]` in `RuneSchema.log`.
2. **Native discovery check:** Confirm `DragonWildsDataRegistrar` discovers the mod's persistence assets from `UAssetRegistry` with zero `<Unknown mod (unindexed ID)>` stashing or save-cleanup pruning.
3. **Additive glue check:** Confirm `[summary]` lines for `recipes`, `buildings`, `mounts`, `regions`, etc. report `errors=0`.
4. **Cross-platform check:** The exact same `<ModId>/paks/` layout works identically on **Steam (`Win64`)**, **Game Pass (`WinGDK`)**, and **Dedicated Server (`Win64`)**.
