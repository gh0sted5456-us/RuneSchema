---
channel: experimental
promote_to: reference/loaders/perks.md
---

# Perks loader (Standalone `SkillPerkData` & All 9 `SkillPerkModule` Types)

The `perks` loader creates or patches standalone `SkillPerkData` entries attachable to **any vanilla or mod skill** (such as Attack, Woodcutting, Mining, Cooking, Farming, Runecrafting, or a custom skill) from `mods/<Mod>/perks/*.json(c)`.

Perks are **inherently save-safe**: Dragonwilds computes unlocked perks dynamically from each skill's level rather than storing perk IDs in character saves, so removing a perk mod never blocks character loading.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/perks/10-perks.jsonc
```

- **Phase:** `GameInstanceInit` (enrolls `NewPerks` into `SkillPerkSubsystem` and refreshes `SkillPerkIndex` so new perks appear in the Skills UI immediately).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/perks.schema.json`
- **Experimental schema download:** [perks.schema.json](../../schemas/perks.schema.json)
- **Cooked PAK lane:** `NativeRegistries.SkillPerks`
- **Config toggles:** `[loaders] perks = true`, `[loaderLogging] perks = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/perks.schema.json",
  "NewPerks": {
    "MasterLumberjack": {
      "Name": "Master Lumberjack",
      "Description": "Logs weigh half as much and unlock the Grand Sawmill.",
      "Skill": "/Game/Gameplay/Character/Player/Skills/SKILL_Woodcutting.SKILL_Woodcutting",
      "Level": 45,
      "StatBuffs": [
        {
          "GameplayEffectData": "/MyMod/GE/GE_WoodcuttingSpeed.GE_WoodcuttingSpeed_C",
          "ModifierAmount": 15.0,
          "ModifierOperation": "Add"
        }
      ],
      "GameplayTags": {
        "Replicated": ["Perk.Woodcutting.MasterLumberjack"]
      },
      "WeightReductions": [
        { "Tag": "Item.Resource.Log", "Multiplier": 0.5 }
      ],
      "Recipes": ["/MyMod/Recipes/RECIPE_HardwoodPlank.RECIPE_HardwoodPlank"],
      "BuildingPieces": ["/MyMod/Buildings/BP_GrandSawmill.BP_GrandSawmill"]
    }
  }
}
```

## Supported `SkillPerkModule_*` types

| JSON Key | Native Module Class | What it grants |
| --- | --- | --- |
| `StatBuffs` | `SkillPerkModule_StatBuff` | Passive attribute modifier with `GameplayEffectData`, `ModifierAmount`, `ModifierOperation`, and UI tooltip flags. |
| `GameplayEffects` | `SkillPerkModule_GameplayEffect` | Applies one or more `DominionGameplayEffectData` classes. |
| `GameplayTags` | `SkillPerkModule_GameplayTags` | Grants `ServerOnly` and/or `Replicated` GameplayTags. |
| `WeightReductions` | `SkillPerkModule_ItemWeightReduction` | Reduces carry weight by `Multiplier` for items matching `Tag`. |
| `Recipes` | `SkillPerkModule_Recipes` | Automatically unlocks crafting/processing `RecipeData` assets. |
| `BuildingPieces` | `SkillPerkModule_BuildingPieces` | Automatically unlocks `BuildingPieceData` pieces. |
| `ProcessingEffects` | `SkillPerkModule_ProcessingStationEffect` | Applies workstation processing effects. |
| `Spell` | `SkillPerkModule_Spell` | Unlocks a `UtilitySpellData` and back-links `OwningPerk`. |
| `Prayer` | `SkillPerkModule_Prayer` | Unlocks a `PrayerDataAsset` and back-links `OwningPerk`. |
