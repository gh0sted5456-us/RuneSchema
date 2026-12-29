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

- **Phase:** `GameInstanceInit` (constructs `/Game/RuneSchema/<Mod>/AI/AI_<Id>.AI_<Id>`, registers it into `AIDataAssetSubsystem.AssetNameToDataMap`, and roots patched AI Blueprint CDOs so GC/reload cannot reset edits).
- **Object paths:** Vanilla AI definitions are Blueprint subclasses of `AIDataAsset`, so their native CDO path has the form `/Path/Asset.Default__Asset_C` (RuneSchema also resolves `/Path/Asset.Asset_C` and `/Path/Asset` to the CDO automatically).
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
      "Template": "/Game/Gameplay/AI/Dragon/DA_AI_Dragon.Default__DA_AI_Dragon_C",
      "AIName": "Elder Dragon",
      "Archetype": "Aggressive",
      "CombatStyle": "Ranged",
      "IsBoss": true,
      "IsColossal": true,
      "DamageMultiplier": 1.8,
      "GameplayTags": ["AI.Type.Dragon", "AI.Tier.Boss"]
    }
  },
  "AI": {
    "/Game/Gameplay/AI/GiantRat/DA_AI_GiantRat.Default__DA_AI_GiantRat_C": {
      "DamageMultiplier": 1.25,
      "VariantAINames": {
        "AI.Variant.Alpha": "Alpha Giant Rat"
      }
    }
  }
}
```
