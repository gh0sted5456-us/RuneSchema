---
channel: experimental
promote_to: reference/loaders/ai.md
---

# AI loader (`AIDataAsset`)

The `ai` loader clones or patches `AIDataAsset` definitions (enemy and boss display names, variant names, archetypes, combat styles, boss/colossal flags, damage multipliers, tags, and movement configs) from `mods/<Mod>/ai/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/ai/10-enemies.jsonc
```

- **Phase:** `GameInstanceInit` (constructs `/Game/RuneSchema/<Mod>/AI/AI_<Id>.AI_<Id>` and registers it into `AIDataAssetSubsystem.AssetNameToDataMap`).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/ai.schema.json`
- **Experimental schema download:** [ai.schema.json](../../schemas/ai.schema.json)
- **Cooked PAK lane:** `NativeRegistries.AIDataAssets`
- **Config toggles:** `[loaders] ai = true`, `[loaderLogging] ai = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/ai.schema.json",
  "NewAI": {
    "ElderDragon": {
      "Template": "/Game/Gameplay/AI/Dragon/DA_AI_Dragon.DA_AI_Dragon",
      "AIName": "Elder Dragon",
      "Archetype": "Aggressive",
      "CombatStyle": "Ranged",
      "IsBoss": true,
      "IsColossal": true,
      "DamageMultiplier": 1.8,
      "GameplayTags": ["AI.Type.Dragon", "AI.Tier.Boss"]
    }
  }
}
```
