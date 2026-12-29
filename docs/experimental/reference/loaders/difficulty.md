---
channel: experimental
promote_to: reference/loaders/difficulty.md
---

# Difficulty loader (`DifficultySettingData`)

The `difficulty` loader creates or patches `DifficultySettingData` entries (World Settings sliders, toggles, adjustability rules, and `Normal`/`Hard`/`Creative`/`Custom` preset defaults) from `mods/<Mod>/difficulty/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/difficulty/10-difficulty.jsonc
```

- **Phase:** `GameInstanceInit` (constructs `/Game/RuneSchema/<Mod>/Difficulty/DIFF_<Id>.DIFF_<Id>` and enrolls into `DifficultyDataSubsystem`).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/difficulty.schema.json`
- **Experimental schema download:** [difficulty.schema.json](../../schemas/difficulty.schema.json)
- **Cooked PAK lane:** `NativeRegistries.DifficultySettings`
- **Config toggles:** `[loaders] difficulty = true`, `[loaderLogging] difficulty = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/difficulty.schema.json",
  "NewSettings": {
    "HarvestYieldMultiplier": {
      "SettingName": "Harvest Yield Multiplier",
      "SettingTag": "Difficulty.Custom.HarvestYield",
      "PlayerAdjustable": "AllModes",
      "CanBeChangedAfterWorldCreation": true,
      "SettingsSection": "Gathering",
      "Slider": {
        "MinValue": 0.5,
        "MaxValue": 5.0,
        "DecimalPlaces": 1,
        "Postfix": "x"
      },
      "PresetDefaults": {
        "Normal": 1.0,
        "Hard": 0.75,
        "Creative": 2.0,
        "Custom": 1.0
      }
    }
  }
}
```
