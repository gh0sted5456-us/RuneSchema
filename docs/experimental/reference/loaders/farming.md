---
channel: experimental
promote_to: reference/loaders/farming.md
---

# Farming loader (`FarmPlantDataAsset`, Stages, Compost, Water & Seeds)

The `farming` loader creates or patches `FarmPlantDataAsset` crops, `FarmPlantStageData` growth stages, `FarmCompostData`, `FarmWaterData`, `SeedHeldEquipmentData` plant bindings, and `CompostChargeData` tiers from `mods/<Mod>/farming/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/farming/10-crops.jsonc
```

- **Phase:** `GameInstanceInit` (enrolls `NewPlants` into `FarmPlantDataSubsystem` with deterministic sorted NetIds for multiplayer/SPUD parity; appends new compost/water assets into `FarmingSubsystem` caches).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/farming.schema.json`
- **Experimental schema download:** [farming.schema.json](../../schemas/farming.schema.json)
- **Cooked PAK lane:** `NativeRegistries.FarmPlants`
- **Config toggles:** `[loaders] farming = true`, `[loaderLogging] farming = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/farming.schema.json",
  "NewStages": {
    "DragonfruitSprout": {
      "CyclesToGrow": 2.0,
      "CyclesToGrowNotPreferred": 3.0,
      "DiseaseChance": 0.05
    }
  },
  "NewCompost": {
    "SuperCompost": {
      "DiseaseChance": -0.5,
      "YieldMultiplier": 1.5,
      "StatusText": "Super Composted"
    }
  },
  "NewWater": {
    "BlessedWater": {
      "DiseaseChance": -0.25,
      "YieldMultiplier": 1.25,
      "StatusText": "Blessed"
    }
  },
  "NewPlants": {
    "Dragonfruit": {
      "DisplayName": "Dragonfruit",
      "Tier": 3.0,
      "BaseYield": 4,
      "DiseaseChance": 0.1,
      "Stages": [
        "/Game/RuneSchema/MyMod/Farming/STAGE_DragonfruitSprout.STAGE_DragonfruitSprout"
      ],
      "HarvestableItem": "/MyMod/Items/ITEM_Dragonfruit.ITEM_Dragonfruit",
      "PlantableIn": ["Farming.Plot.Large"],
      "IsBerryBush": true,
      "HarvestXpFactor": 1.5
    }
  },
  "Seeds": {
    "/MyMod/Items/SEED_Dragonfruit.SEED_Dragonfruit": "/Game/RuneSchema/MyMod/Farming/PLANT_Dragonfruit.PLANT_Dragonfruit"
  },
  "CompostCharges": {
    "/MyMod/Items/ITEM_SuperCompostCharge.ITEM_SuperCompostCharge": 3
  }
}
```

## Sections

| Section | Native Class | Generated Path / Target |
| --- | --- | --- |
| `NewPlants` / `Plants` | `FarmPlantDataAsset` | `/Game/RuneSchema/<Mod>/Farming/PLANT_<Id>.PLANT_<Id>` (enrolled in `FarmPlantDataSubsystem`) |
| `NewStages` / `Stages` | `FarmPlantStageData` | `/Game/RuneSchema/<Mod>/Farming/STAGE_<Id>.STAGE_<Id>` |
| `NewCompost` / `Compost` | `FarmCompostData` | `/Game/RuneSchema/<Mod>/Farming/COMPOST_<Id>.COMPOST_<Id>` |
| `NewWater` / `Water` | `FarmWaterData` | `/Game/RuneSchema/<Mod>/Farming/WATER_<Id>.WATER_<Id>` |
| `Seeds` | `SeedHeldEquipmentData` | Binds `FarmPlantData` on seed equipment items |
| `CompostCharges` | `CompostChargeData` | Sets integer `CompostLevel` (`0..100`) |
