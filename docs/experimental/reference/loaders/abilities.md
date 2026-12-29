---
channel: experimental
promote_to: reference/loaders/abilities.md
---

# Abilities loader (`ModularAbilityData` & `AbilityModule_Static`)

The `abilities` loader clones or patches `ModularAbilityData` assets (combat spells, weapon special attacks, and tool abilities) and supports targeted edits on their `AbilityModule_Static` subobjects via `ModulePatches` from `mods/<Mod>/abilities/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/abilities/10-abilities.jsonc
```

- **Phase:** `GameInstanceInit` (automatically enrolled into `ModularAbilityDataSubsystem` with deterministic NetIds; distinct from `UtilitySpellData`).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/abilities.schema.json`
- **Experimental schema download:** [abilities.schema.json](../../schemas/abilities.schema.json)
- **Cooked PAK lane:** `NativeRegistries.CombatSpells`
- **Config toggles:** `[loaders] abilities = true`, `[loaderLogging] abilities = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/abilities.schema.json",
  "NewAbilities": {
    "FireNova": {
      "Template": "/Game/Gameplay/Abilities/Magic/DA_Ability_Fireball.DA_Ability_Fireball",
      "AbilityTag": "Ability.Spell.FireNova",
      "AllowActivationWhileFalling": true,
      "ModulePatches": [
        {
          "ClassName": "Damage",
          "Properties": {
            "BaseDamage": 75.0
          }
        },
        {
          "ClassName": "CostStamina",
          "Properties": {
            "StaminaCost": 18.0
          }
        }
      ]
    }
  }
}
```

When cloning via `NewAbilities`, any `AbilityModule_Static` targeted by `ModulePatches` is deep-cloned with the new ability as its outer before writing `Properties`, so the vanilla template's modules are never mutated.
