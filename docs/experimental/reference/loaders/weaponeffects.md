---
channel: experimental
promote_to: reference/loaders/weaponeffects.md
---

# Weapon Effects loader (`HeldEquipmentEffectData`)

The `weaponeffects` loader creates or patches `HeldEquipmentEffectData` assets — weapon oils, imbues, enchants, damage/force multipliers, extra elemental damage events, and on-hit/on-crit/on-equip GameplayEffects — from `mods/<Mod>/weaponeffects/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/weaponeffects/10-oils.jsonc
```

- **Phase:** `GameInstanceInit` (automatically discovered and NetId-enrolled into `HeldEquipmentEffectDataSubsystem`).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/weaponeffects.schema.json`
- **Experimental schema download:** [weaponeffects.schema.json](../../schemas/weaponeffects.schema.json)
- **Cooked PAK lane:** `NativeRegistries.EquipmentEffects`
- **Save cleanup:** Automatic — orphaned `MagicalHeldEquipmentEffect` and `PhysicalHeldEquipmentEffect` IDs on inventory/loadout items are stripped cleanly on mod removal while preserving the weapon itself.
- **Config toggles:** `[loaders] weaponeffects = true`, `[loaderLogging] weaponeffects = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/weaponeffects.schema.json",
  "NewEffects": {
    "VenomOil": {
      "Name": "Venom Oil",
      "EffectCategory": "Physical",
      "TimeLimitSeconds": 300.0,
      "RemoveOnUnequip": false,
      "AdditiveDamageMultiplier": 0.25,
      "ForceMultiplier": 1.0,
      "AdditiveDamageTypes": ["Damage.Type.Poison"],
      "OnHitEffect": "/MyMod/GE/GE_VenomDoT.GE_VenomDoT_C",
      "Icon": "/MyMod/UI/T_Icon_VenomOil.T_Icon_VenomOil",
      "AudioOverrideTag": "Audio.WeaponEffect.Poison"
    }
  }
}
```
