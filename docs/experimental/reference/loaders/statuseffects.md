---
channel: experimental
promote_to: reference/loaders/statuseffects.md
---

# Status Effects loader (`StatusEffectData`)

The `statuseffects` loader creates or patches `StatusEffectData` HUD definitions (effect tag, name, description, HUD icon, progress bar visibility, display threshold, dual tint colors, and idle pose animation) from `mods/<Mod>/statuseffects/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/statuseffects/10-status.jsonc
```

- **Phase:** `GameInstanceInit` (constructs rooted `/Game/RuneSchema/<Mod>/StatusEffects/STATUS_<Id>.STATUS_<Id>` assets).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/statuseffects.schema.json`
- **Experimental schema download:** [statuseffects.schema.json](../../schemas/statuseffects.schema.json)
- **Cooked PAK lane:** `NativeRegistries.StatusEffects`
- **Config toggles:** `[loaders] statuseffects = true`, `[loaderLogging] statuseffects = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/statuseffects.schema.json",
  "NewStatusEffects": {
    "Frostbite": {
      "EffectTag": "Status.Elemental.Frostbite",
      "EffectName": "Frostbite",
      "EffectDescription": "Bitter cold slows stamina recovery.",
      "HUDIcon": "/MyMod/UI/T_Status_Frostbite.T_Status_Frostbite",
      "ShowOnHUD": true,
      "ShowProgressBar": true,
      "DisplayThreshold": 0.1,
      "Color1": [80, 180, 255, 255],
      "Color2": [20, 70, 160, 255]
    }
  }
}
```
