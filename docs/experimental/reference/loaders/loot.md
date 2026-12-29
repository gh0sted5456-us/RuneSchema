---
channel: experimental
promote_to: reference/loaders/loot.md
---

# Loot loader (Conflict-Free Additive Loot Tables)

The `loot` loader performs **conflict-free additive merges** onto native Dragonwilds loot DataTables (`LootDropTableRow`, `LootDropEnemyTableRow`, `LootItemSet`, and `LootItemSetRoll`) from `mods/<Mod>/loot/*.json(c)`. Multiple mods can add drops, recipes, or item sets to the same enemy or chest table without overwriting each other.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/loot/10-drops.jsonc
```

- **Phase:** `GameInstanceInit` (runs once at startup after items and recipes are registered; zero runtime hooks).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/loot.schema.json`
- **Experimental schema download:** [loot.schema.json](../../schemas/loot.schema.json)
- **Config toggles:** `[loaders] loot = true`, `[loaderLogging] loot = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/loot.schema.json",
  "LootTables": [
    {
      "Table": "/Game/Gameplay/Loot/DT_LootDropTables.DT_LootDropTables",
      "Row": "GoblinDrops",
      "Conditions": ["NightTime"],
      "AddResources": [
        {
          "Item": "/MyMod/Items/ITEM_BloodShard.ITEM_BloodShard",
          "MinAmount": 1,
          "MaxAmount": 3,
          "DropChance": 0.25,
          "OnlyDamageInflictors": true
        }
      ],
      "AddRecipes": [
        {
          "Recipe": "/MyMod/Recipes/RECIPE_BloodBlade.RECIPE_BloodBlade",
          "DropChance": 0.1
        }
      ]
    }
  ],
  "EnemyLoot": [
    {
      "Table": "/Game/Gameplay/Loot/DT_EnemyLootTables.DT_EnemyLootTables",
      "Row": "Goblin",
      "AddPowerLevelTables": [
        {
          "MinimumPowerLevel": 1,
          "TableHandles": [
            {
              "DataTable": "/Game/Gameplay/Loot/DT_LootDropTables.DT_LootDropTables",
              "RowName": "GoblinDrops"
            }
          ]
        }
      ]
    }
  ],
  "ItemSets": [
    {
      "Table": "/Game/Gameplay/Loot/DT_LootItemSets.DT_LootItemSets",
      "Row": "RareGems",
      "AddItems": [
        { "Item": "/MyMod/Items/ITEM_Onyx.ITEM_Onyx", "MinAmount": 1, "MaxAmount": 1, "DropChance": 0.15 }
      ]
    }
  ],
  "ItemSetRolls": [
    {
      "Table": "/Game/Gameplay/Loot/DT_LootItemSetRolls.DT_LootItemSetRolls",
      "Row": "VaultChest",
      "MinAdditionalSetRolls": 1,
      "MaxAdditionalSetRolls": 3,
      "AddAdditionalItemSets": [
        {
          "DataTable": "/Game/Gameplay/Loot/DT_LootItemSets.DT_LootItemSets",
          "RowName": "RareGems",
          "DropChance": 0.2
        }
      ]
    }
  ]
}
```

## Sections

| Section | Native Row Struct | Additive Operations |
| --- | --- | --- |
| `LootTables` | `LootDropTableRow` | Appends `AddResources` (`SpawnableResource`) and `AddRecipes` (`GrantableRecipe`); optionally updates `DropChance` and `Conditions` (`DayTime` / `NightTime`). |
| `EnemyLoot` | `LootDropEnemyTableRow` | Appends `AddPowerLevelTables` (`LootDropPowerLevelTableList`) into `TablesByPowerLevel`. |
| `ItemSets` | `LootItemSet` | Appends `AddItems` (`SpawnableResource`) into `SpawnableItems`. |
| `ItemSetRolls` | `LootItemSetRoll` | Appends `AddGuaranteedItemSets`, `AddGuaranteedStandaloneItems`, and `AddAdditionalItemSets`; optionally tunes `MinAdditionalSetRolls` / `MaxAdditionalSetRolls`. |
