---
channel: experimental
promote_to: modders/custom-skills.md
---

!!! info "Experimental · 1.0 Pre-release"
    This guide describes the `skills` loader on the `experimental` branch (`0.9.0.9+`, UE4SS v4.0.0+).
    For the full field specification, see the [Skills loader reference](../reference/loaders/skills.md)
    and [skills.schema.json](../../schemas/skills.schema.json).

# Creating Custom Skills, XP Sources & Perks (`skills` How-To)

This walkthrough shows how to add a brand-new skill to Dragonwilds **from JSON alone** (no Unreal Editor or `.pak` file needed), feed it XP from gameplay events or other skills, unlock perks (including custom utility spells, gameplay effects, recipes, triggers, and `.bk2` preview videos), and place it cleanly in the Skills panel.

---

## Mod Folder Layout

Place one or more `.json` / `.jsonc` files inside your mod's `skills/` folder:

```text
RuneSchema/
  mods/
    MySkillMod/
      skills/
        10-skills.jsonc
      videos/                  # Optional: .bk2 clips for Perks[].Video
        arcana_surge.bk2
      paks/                    # Optional: only if using cooked SkillData/GE/icons
        MySkillMod_P.pak
```

- **When it loads:** `GameInstanceInit` (runs after `spells` so perks can reference JSON `NewSpells`, and before characters are built).
- **Restart required:** Restart Dragonwilds after editing `skills/*.json(c)`.
- **Enable detailed logs while testing:** In `RuneSchema/settings/settings.ini`:
  ```ini
  [loaderLogging]
  skills = true
  ```

---

## Walkthrough 1: Create a New Skill From JSON Alone (`NewSkills`)

Create `RuneSchema/mods/MySkillMod/skills/10-skills.jsonc`:

```jsonc
{
  "NewSkills": {
    "Arcana": {
      "Name": "Arcana",
      "Description": "Mastery of utility magic, runic attunement, and arcane rituals.",
      "HowToLevel": "Cast utility spells and practice Magic to level Arcana.",
      "MaxLevel": 99,
      "MenuAfter": "/Game/Gameplay/Character/Player/Skills/SKILL_Magic.SKILL_Magic",
      "XPFromSkills": [
        {
          "Skill": "/Game/Gameplay/Character/Player/Skills/SKILL_Magic.SKILL_Magic",
          "Share": 0.5
        }
      ],
      "Perks": [
        {
          "Id": "ArcaneInsight",
          "Level": 5,
          "Name": "Arcane Insight",
          "Description": "Unlocks the Swift Windstep utility spell.",
          "Spell": "/Game/RuneSchema/MySpellMod/Spells/USD_SwiftWindstep.USD_SwiftWindstep",
          "Video": "videos/arcana_surge.bk2"
        }
      ]
    }
  }
}
```

### What RuneSchema handles automatically

1. Clones `Template` (defaults to vanilla `SKILL_Magic`) into `/Game/RuneSchema/MySkillMod/Skills/SKILL_Arcana.SKILL_Arcana` with a deterministic `PersistenceID`.
2. Allocates a unique free `/Script/Dominion.ESkill` enum value (avoiding collisions with all vanilla and modded skills) and appends its name to `ESkill`.
3. Inserts the skill into `DA_SkillOrderData` right after `MenuAfter` so it appears in both the **Skills panel** and the **Spellbook**.
4. Enrolls the skill into `SkillSubsystem` and each perk into `SkillPerkSubsystem`, back-linking `UtilitySpellData.OwningPerk` automatically whenever `Perks[].Spell` is set.
5. Relocates the Character Select *Achievements Disabled* banner to top-left so extra skill rows never collide with it.

---

## Walkthrough 2: Award XP From Game Events (`XPSources`)

Add `XPSources` to any `NewSkills`, cooked `Skills`, or vanilla `GameSkills` entry to award XP whenever a reflected Unreal `UFunction` runs:

```jsonc
{
  "NewSkills": {
    "Warding": {
      "Name": "Warding",
      "Description": "Deflect incoming blows and endure harsh battles.",
      "XPSources": [
        {
          "Id": "perfect-block",
          "Function": "/Script/Dominion.BlockingComponent:OnBlockSuccess",
          "XP": 15,
          "Subject": "Self",
          "CooldownSeconds": 0.5
        }
      ]
    }
  }
}
```

### Finding function paths safely

Set `skillFunctionWatch = "Block,Spell,Harvest"` in `RuneSchema/settings/settings.ini` and launch the game. RuneSchema hooks matching game `UFunction`s read-only and logs their exact `/Script/...` paths and parameter names so you can copy them into `Function`, `Subject`, and `Where` without guessing. Clear `skillFunctionWatch = ""` when done.

---

## Walkthrough 3: Add Per-Level Stat Bands (`MinorPerks`) & Reactive Perk Triggers

- **Minor perk stat bands (`MinorPerks`):** Show per-level bonus rows inside the Skills panel by referencing a cooked `DominionGameplayEffectData` class with `Data.AmountToModify.Value`:
  ```jsonc
  "MinorPerks": {
    "Effect": "/MySkillMod/GE/GE_ArcanaSpeed.GE_ArcanaSpeed_C",
    "Bands": [
      { "To": 25, "Amount": 0.02, "Text": "+2% utility movement speed per level (1–25)" },
      { "To": 99, "Amount": 0.01, "Text": "+1% utility movement speed per level (26–99)" }
    ]
  }
  ```
- **Perk triggers (`Triggers`):** Fire gameplay effects, heal/restore stamina, or grant bonus XP with a configurable `Chance`, `Targets` (`Self`, `Nearby`, `Others`), `Radius`, `CooldownSeconds`, and `EndOn` lifecycle rules whenever the player has unlocked that perk's level.

---

## Walkthrough 4: Extend Vanilla Skills (`GameSkills`) & Spell XP Routing (`SpellXP`)

Add new XP sources to any vanilla skill without modifying its cooked asset:

```jsonc
{
  "GameSkills": {
    "/Game/Gameplay/Character/Player/Skills/SKILL_Artisan.SKILL_Artisan": {
      "XPSources": [
        {
          "Id": "custom-craft",
          "Function": "/Script/Dominion.CraftingComponent:Server_CraftRecipe",
          "XP": 10,
          "CooldownSeconds": 1.0
        }
      ]
    }
  }
}
```

To route spell-damage XP to a custom skill while wearing specific mod-owned gear, use `SpellXP`:

```jsonc
{
  "SpellXP": [
    {
      "Id": "shadow-staff-xp",
      "WhileEquipped": [
        "/MySkillMod/Items/ITEM_ShadowStaff.ITEM_ShadowStaff"
      ],
      "XPEvent": {
        "DataTable": "/MySkillMod/Data/DT_ShadowXP.DT_ShadowXP",
        "RowName": "SpellDamage"
      }
    }
  ]
}
```

---

## Save Safety & RSSaves Integration

- Skill XP is stored in character saves under each skill's `PersistenceID`.
- With bundled **RSSaves** enabled, removing a custom skill mod preserves that skill's earned XP in RSSaves' companion record so reinstalling the mod later restores your exact level automatically.
- For complete cooked `SkillData` examples (such as restoring Defence, Herblore, or Thieving), inspect the [Skills loader reference](../reference/loaders/skills.md) and the [RetiredSkills example](https://github.com/gh0sted5456-us/RuneSchema/tree/experimental/docs/examples/RetiredSkills).
