---
channel: experimental
promote_to: reference/loaders/trees.md
---

# Trees loader (`TreeData`, `TreeGrowStagesDataAsset` & `HeldTreeSeedData`)

The `trees` loader creates or patches `TreeData` felling/log definitions, `TreeGrowStagesDataAsset` sapling growth sequences, and `HeldTreeSeedData` planting bindings from `mods/<Mod>/trees/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/trees/10-trees.jsonc
```

- **Phase:** `GameInstanceInit` (enrolls `NewTrees` into `TreeDataSubsystem` and `NewTreeGrowth` into `TreeGrowingDataSubsystem` with deterministic sorted NetIds matching SPUD `GrowingTreeSaveData.GrowStagesDataAssetPersistenceId`).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/trees.schema.json`
- **Experimental schema download:** [trees.schema.json](../../schemas/trees.schema.json)
- **Cooked PAK lanes:** `NativeRegistries.Trees`, `NativeRegistries.TreeGrowth`
- **Config toggles:** `[loaders] trees = true`, `[loaderLogging] trees = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/trees.schema.json",
  "NewTrees": {
    "MagicTree": {
      "Template": "/Game/Gameplay/Trees/DA_Tree_Oak.DA_Tree_Oak",
      "MaxInitialToppleForce": 5000.0
    }
  },
  "NewTreeGrowth": {
    "MagicSapling": {
      "Template": "/Game/Gameplay/Trees/Growth/DA_TreeGrow_Oak.DA_TreeGrow_Oak",
      "FullyGrownActorMinScale": 0.9,
      "FullyGrownActorMaxScale": 1.2
    }
  },
  "TreeSeeds": {
    "/MyMod/Items/ITEM_MagicAcorn.ITEM_MagicAcorn": {
      "TreeGrowStagesData": "/Game/RuneSchema/MyMod/Trees/TREEGROW_MagicSapling.TREEGROW_MagicSapling",
      "ValidPlantingRegions": ["Location.Region.TempleWoods"]
    }
  }
}
```

## Sections

| Section | Native Class | Generated Path / Target |
| --- | --- | --- |
| `NewTrees` / `Trees` | `TreeData` | `/Game/RuneSchema/<Mod>/Trees/TREE_<Id>.TREE_<Id>` (`TreeDataSubsystem`) |
| `NewTreeGrowth` / `TreeGrowth` | `TreeGrowStagesDataAsset` | `/Game/RuneSchema/<Mod>/Trees/TREEGROW_<Id>.TREEGROW_<Id>` (`TreeGrowingDataSubsystem`) |
| `TreeSeeds` | `HeldTreeSeedData` | Sets `TreeGrowStagesData` and `ValidPlantingRegions` tag container |
