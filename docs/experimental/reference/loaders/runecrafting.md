---
channel: experimental
promote_to: reference/loaders/runecrafting.md
---

# Runecrafting loader (`RunecraftingData`, `Difficulty` & `ColorData`)

The `runecrafting` loader tunes `RunecraftingData` (attunement/infusion tolerances, phase durations, auto-craft/attune XP multipliers, and per-recipe bonus XP multipliers), `RunecraftingDifficultyData` (bonus rewards, crack limits, infusion phase timings), and `RunecraftingColorData` from `mods/<Mod>/runecrafting/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/runecrafting/10-altars.jsonc
```

- **Phase:** `GameInstanceInit` (patches live altar DataAssets once at startup; zero runtime ticking).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/runecrafting.schema.json`
- **Experimental schema download:** [runecrafting.schema.json](../../schemas/runecrafting.schema.json)
- **Cooked PAK lane:** `NativeRegistries.Runecrafting`
- **Config toggles:** `[loaders] runecrafting = true`, `[loaderLogging] runecrafting = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/runecrafting.schema.json",
  "Runecrafting": {
    "/Game/Gameplay/Runecrafting/DA_RunecraftingData.DA_RunecraftingData": {
      "AttunementAngleTolerance": 22.0,
      "XPMultiplierAttune": 1.5,
      "AddBonusXPMultipliers": {
        "/MyMod/Recipes/RECIPE_BloodRune.RECIPE_BloodRune": 2.0
      }
    }
  },
  "Difficulty": {
    "/Game/Gameplay/Runecrafting/DA_RunecraftingDifficulty_Tier3.DA_RunecraftingDifficulty_Tier3": {
      "BonusReward": 2.0,
      "InfusionNumMaxCracks": 4
    }
  }
}
```
