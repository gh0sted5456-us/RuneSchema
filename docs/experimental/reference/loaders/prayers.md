---
channel: experimental
promote_to: reference/loaders/prayers.md
---

# Prayers loader (`PrayerDataAsset` & `GodDataAsset`)

The `prayers` loader creates or patches `PrayerDataAsset` and `GodDataAsset` definitions and auto-generates `SkillPerkModule_Prayer` unlock perks from `mods/<Mod>/prayers/*.json(c)` at `GameInstanceInit`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/prayers/10-prayers.jsonc
```

- **Phase:** `GameInstanceInit` (enrolled into `PrayerDataSubsystem`, `GodDataSubsystem`, and `SkillPerkSubsystem` before world entry; zero runtime ticking).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/prayers.schema.json`
- **Experimental schema download:** [prayers.schema.json](../../schemas/prayers.schema.json)
- **Config toggles:** `[loaders] prayers = true`, `[loaderLogging] prayers = false`
- **Save cleanup:** Automatic — orphaned entries in `PrayersUnlocked`, `EquippedPrayer`, `ActivePrayer`, `SelectedPrayers`, and `AlignedGod` are pruned cleanly on mod removal without wiping unrelated character progress.

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/prayers.schema.json",
  "NewGods": {
    "Zaros": {
      "Name": "Zaros",
      "Icon": "/MyMod/UI/T_Icon_Zaros.T_Icon_Zaros"
    }
  },
  "NewPrayers": {
    "SoulSplit": {
      "Name": "Soul Split",
      "Description": "Siphons life from foes on hit.",
      "EffectsDescription": "Heals for {Heal}% of damage dealt.",
      "EffectsDescriptionFormatArguments": { "Heal": "10" },
      "PointsCost": 2,
      "Order": 90,
      "GameplayEffect": "/MyMod/GE/GE_Prayer_SoulSplit.GE_Prayer_SoulSplit_C",
      "AssociatedGod": "/Game/RuneSchema/MyMod/Prayers/GOD_Zaros.GOD_Zaros",
      "Unlock": {
        "Skill": "/Game/Gameplay/Character/Player/Skills/SKILL_Prayer.SKILL_Prayer",
        "Level": 25
      }
    }
  },
  "Prayers": {
    "/Game/Gameplay/Prayers/DA_Prayer_ProtectFromMelee.DA_Prayer_ProtectFromMelee": {
      "PointsCost": 1
    }
  }
}
```

## Sections

| Section | Native Class | Behavior |
| --- | --- | --- |
| `NewGods` | `/Script/Dominion.GodDataAsset` | Builds `/Game/RuneSchema/<Mod>/Prayers/GOD_<Id>.GOD_<Id>` and enrolls in `GodDataSubsystem`. |
| `Gods` | `/Script/Dominion.GodDataAsset` | Patches existing vanilla or cooked gods by full object path. |
| `NewPrayers` | `/Script/Dominion.PrayerDataAsset` | Builds `/Game/RuneSchema/<Mod>/Prayers/PRAYER_<Id>.PRAYER_<Id>`, enrolls in `PrayerDataSubsystem`, and optionally auto-generates a `SkillPerkData` with `SkillPerkModule_Prayer` via `Unlock`. |
| `Prayers` | `/Script/Dominion.PrayerDataAsset` | Patches existing prayers (cost, order, icons, sounds, `GameplayEffect`, `AssociatedGod`, `OwningPerk`). |
