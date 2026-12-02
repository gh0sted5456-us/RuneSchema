---
channel: experimental
promote_to: modders/utility-spells.md
---

!!! info "Experimental · 1.0 Pre-release"
    This guide describes the `spells` loader on the `experimental` branch (`0.9.0.9+`, UE4SS v4.0.0+).
    For the full field specification, see the [Spells loader reference](../reference/loaders/spells.md).

# Creating & Registering Utility Spells (`spells` Loader Guide)

This guide walks through creating custom **UtilityMagic** spells, unlocking them through skills and perks, tuning vanilla spells, adding spell combinations, and registering detection FX or special-requirement text — **using JSON alone** (no Unreal Editor required) or alongside cooked `.pak` assets.

For the complete field schema, see [Spells loader reference](../reference/loaders/spells.md) and [spells.schema.json](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/docs/schemas/spells.schema.json).

---

## Mod Folder Layout

Put one or more `.json` or `.jsonc` files inside your mod's `spells/` folder:

```text
RuneSchema/
  mods/
    MySpellMod/
      spells/
        10-spells.jsonc
      videos/                  # Optional: .bk2 preview clips for Unlock.Video
        arcane_rush.bk2
      paks/                    # Optional: only if referencing custom cooked GEs/BPs/icons
        MySpellMod_P.pak
```

- **When it loads:** `GameInstanceInit` (runs *before* `UtilitySpellDataSubsystem` enrollment and *before* `skills` / `SkillPerks`, so skill perks can reference JSON-created spells immediately).
- **Restart required:** Changes to `spells/*.json(c)` take effect after restarting Dragonwilds.
- **Enable detailed logs while developing:** In `RuneSchema/settings/settings.ini`, set:
  ```ini
  [loaderLogging]
  spells = true
  ```

---

## Walkthrough 1: Clone & Customize a Vanilla Spell (Zero Cooking)

The fastest way to create a new utility spell is to clone a vanilla `UtilitySpellData` template under `NewSpells` and override its name, cooldown, rune cost, and unlock level.

Create `RuneSchema/mods/MySpellMod/spells/10-spells.jsonc`:

```jsonc
{
  "NewSpells": {
    "SwiftWindstep": {
      "Name": "Swift Windstep",
      "Template": "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep",
      "Cooldown": 6.0,
      "AllowWhileFalling": true,
      "RuneCost": [
        { "Item": "/Game/Gameplay/Items/Runes/ITEM_Rune_Air.ITEM_Rune_Air", "Count": 1 }
      ],
      "StaminaCost": 10.0,
      "Unlock": {
        "Skill": "/Game/Gameplay/Character/Player/Skills/SKILL_Magic.SKILL_Magic",
        "Level": 5,
        "PerkName": "Swift Windstep",
        "Description": "A lighter, faster Windstep with half the cooldown.",
        "Video": "videos/swift_windstep.bk2"
      }
    }
  }
}
```

### What RuneSchema does automatically at startup

1. Builds a rooted `UtilitySpellData` asset at:
   ```text
   /Game/RuneSchema/MySpellMod/Spells/USD_SwiftWindstep.USD_SwiftWindstep
   ```
2. Generates a deterministic 22-character `PersistenceID` (seeded from `MySpellMod` + `SwiftWindstep`) so saves and multiplayer peers always agree.
3. Clones the template's runtime modules onto the new spell (never mutating vanilla `USD_Windstep`) and applies your `RuneCost` and `StaminaCost` overrides.
4. Enrolls the spell into `UtilitySpellDataSubsystem` (including `NetIdToData` / `DataToNetIdMap` for multiplayer).
5. Because `Unlock` is present, builds `/Game/RuneSchema/MySpellMod/Spells/PERK_Spell_SwiftWindstep.PERK_Spell_SwiftWindstep`, attaches `SkillPerkModule_Spell`, sets `UtilitySpellData.OwningPerk`, enrolls the perk into `SkillPerkSubsystem`, and refreshes the Spellbook / Skills panel perk index.

> **Tip:** To make a spell usable immediately without any skill unlock, omit `Unlock` and set `"NeedsUnlocking": false`.

---

## Walkthrough 2: Build a Custom Spell From Scratch (Custom Modules)

If you want custom gameplay behavior instead of inheriting the template's runtime modules, supply any of `Effects`, `UtilitySpellClass`, `BlueprintGraphClass`, `SpawnActor`, or `SpawnVFX` (or set `"ReplaceModules": true`). RuneSchema then builds a clean `Modules` list containing only what you declared.

```jsonc
{
  "NewSpells": {
    "ArcaneSurge": {
      "Name": "Arcane Surge",
      "Cooldown": 20.0,
      "CastType": "Instant",
      "NeedsUnlocking": false,
      "RuneCost": [
        { "Item": "/Game/Gameplay/Items/Runes/ITEM_Rune_Air.ITEM_Rune_Air", "Count": 2 },
        { "Item": "/Game/Gameplay/Items/Runes/ITEM_Rune_Fire.ITEM_Rune_Fire", "Count": 1 }
      ],
      "StaminaCost": 15.0,
      "Duration": 12.0,
      "Effects": [
        {
          "Effect": "/MySpellMod/GE/GE_ArcaneSurge.GE_ArcaneSurge_C",
          "Target": "SpellOwner",
          "Trigger": "Immediate",
          "RemoveOnShutdown": true,
          "RemoveSameBeforeApply": true
        }
      ],
      "SpawnVFX": {
        "ActorClass": "/MySpellMod/VFX/BP_ArcaneSurgeVFX.BP_ArcaneSurgeVFX_C",
        "BlockExpiration": false
      },
      "CastXPEvent": {
        "DataTable": "/MySpellMod/Data/DT_SpellXP.DT_SpellXP",
        "RowName": "ArcaneSurge"
      }
    }
  }
}
```

### Module options at a glance

| JSON field | Unreal module created | Key options |
| --- | --- | --- |
| `RuneCost` | `SpellModule_CostItems` | Array of `{ "Item": "<ItemData path>", "Count": 1..9999 }`. Pass `[]` to make a spell free. |
| `StaminaCost` | `SpellModule_CostStamina` | `0..10000` (`0` removes stamina cost). |
| `Duration` | `SpellModule_ExpireAfterDuration` | `0.05..3600` seconds before the spell expires. |
| `CastXPEvent` | `SpellModule_Cast` | `{ "DataTable": "...", "RowName": "..." }` XP row awarded on cast. |
| `Effects` | `SpellModule_GameplayEffect` | Class path (`..._C`) or object with `Target` (`SpellOwner`, `OverlappedTargets`, `CollisionTarget`, `SpellTargetActors`), `Trigger` (`Immediate`, `FinishedCasting`, `StartedExpiring`, `Expired`), `IgnoreOwner`, `RemoveOnShutdown`, `RemoveSameBeforeApply`. |
| `UtilitySpellClass` | `SpellModule_UtilityMagic` | Class path deriving from `/Script/Dominion.UtilitySpell`. |
| `BlueprintGraphClass` | `SpellModule_Blueprint` | Class path deriving from `/Script/Dominion.SpellModuleBlueprintGraph`. |
| `SpawnActor` | `SpellModule_SpawnActor` / `SpellModule_SpawnActorAsync` | `{ "ActorClass": "..._C", "Attach": false, "UseTargetTransform": true, "Lifespan": 0 }`. Setting `Lifespan > 0` uses async timed spawning. |
| `SpawnVFX` | `SpellModule_SpawnVFX` | `{ "ActorClass": "..._C", "BlockExpiration": false }`. |

### Placed & Aimed Spells

For spells that use the ground/target placement preview (`"CastType": "Placed"` or `"Aimed"`), add:

```jsonc
{
  "CastType": "Placed",
  "PlacementActorClass": "/Game/Gameplay/UtilityMagic/PerkSpells/CabbageRain/BP_SpellPlacementVisualizer_CabbageRain.BP_SpellPlacementVisualizer_CabbageRain_C",
  "PlacementAdjustment": "Distance",   // "None", "Distance", "Rotation", or "Scale"
  "MaxPlacementDistance": 2500.0,
  "DistanceAboveGround": 0.0,
  "AlwaysPlaceOnSurface": true
}
```

---

## Walkthrough 3: Unlock a JSON Spell From a Custom `NewSkills` Skill

Because `spells` runs before `skills`, you can link them in **either** direction:

- **Option A (recommended when defining perks on a custom skill):** omit `Unlock` in `spells/10-spells.jsonc`, and reference the generated spell path directly in `skills/10-skills.jsonc`:
  ```jsonc
  {
    "NewSkills": {
      "Arcana": {
        "Name": "Arcana",
        "Perks": [
          {
            "Id": "ArcaneSurge",
            "Level": 10,
            "Name": "Arcane Surge",
            "Description": "Unlocks the Arcane Surge utility spell.",
            "Spell": "/Game/RuneSchema/MySpellMod/Spells/USD_ArcaneSurge.USD_ArcaneSurge"
          }
        ]
      }
    }
  }
  ```
  RuneSchema automatically wires `USD_ArcaneSurge.OwningPerk` back to that perk so the spell appears under **Arcana** in the Spellbook.

- **Option B (standalone spell unlocking on a custom or vanilla skill):** put `"Unlock": { "Skill": "/Game/RuneSchema/MySkillMod/Skills/SKILL_Arcana.SKILL_Arcana", "Level": 10 }` directly inside `NewSpells` in `spells/10-spells.jsonc`.

---

## Walkthrough 4: Tune Existing Vanilla or Cooked Spells (`UtilitySpells`)

Use `UtilitySpells` to adjust cooldowns, rune costs, stamina costs, duration, display text, icons, or `OwningPerk` on any existing spell without creating a duplicate:

```jsonc
{
  "UtilitySpells": {
    "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep": {
      "Cooldown": 4.0,
      "RuneCost": [],
      "StaminaCost": 5.0
    },
    "/Game/Gameplay/UtilityMagic/PerkSpells/HomeTeleport/USD_HomeTeleport.USD_HomeTeleport": {
      "Cooldown": 30.0
    }
  }
}
```

---

## Walkthrough 5: Spell Combinations, Detection FX & Requirement Text

All three global `UtilityMagicSettings` registries can be populated directly from `spells/*.json(c)`:

```jsonc
{
  "Combinations": [
    {
      "Spell1": "/Game/Gameplay/UtilityMagic/PerkSpells/FireSpirit/USD_FireSpirit.USD_FireSpirit",
      "Spell2": "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep",
      "CombinationSpell": "/Game/RuneSchema/MySpellMod/Spells/USD_ArcaneSurge.USD_ArcaneSurge",
      "TransformType": "Midpoint"
    }
  ],
  "DetectionFX": {
    "Detection.Mithril": {
      "Color": [0.15, 0.85, 1.0, 1.0],
      "DepthStencilValue": 2
    }
  },
  "RequirementText": {
    "UtilityMagic.SpecialRequirement.OpenSky": "Must be cast outdoors."
  }
}
```

- `Combinations` appends to `USC_UtilitySpellCombinations` (`TransformType`: `"ExistingSpell"`, `"NewSpell"`, `"Midpoint"`, `"TypeOfSpell1"`, or `"TypeOfSpell2"`).
- `DetectionFX` adds/updates entries in `UtilityMagicSettings.TargetTagToDetectionSpellFXConfig` (`Color` is linear `[R, G, B]` or `[R, G, B, A]`).
- `RequirementText` adds/updates entries in `DA_UtilityMagic_SpecialRequirementsTagToText.TagToTextMap`.

---

## Walkthrough 6: Cooked `UtilitySpellData` Assets in a PAK

If you authored a `UtilitySpellData` (plus custom Blueprints, visualizers, or perks) in Unreal Editor:

1. Place your cooked `.pak` / `.utoc` / `.ucas` in `RuneSchema/mods/<ModName>/paks/`.
2. Declare the cooked spell (and any cooked perk) in `RuneSchema/mods/<ModName>/registry/10-registry.jsonc`:
   ```jsonc
   {
     "NativeRegistries": {
       "UtilitySpells": [
         "/MyMod/Spells/USD_MyCookedSpell.USD_MyCookedSpell"
       ],
       "SkillPerks": [
         "/MyMod/Perks/PERK_MyCookedSpell.PERK_MyCookedSpell"
       ]
     }
   }
   ```
3. RuneSchema enrolls the spell into `UtilitySpellDataSubsystem`, enrolls the perk into `SkillPerkSubsystem`, and automatically back-links `UtilitySpellData.OwningPerk` if left unset on the cooked asset.
4. If your spell uses a custom `UtilitySpellPlacementVisualizer` subclass with `PermittedLocationTagsForPlacement`, RuneSchema's `RegionBridge` automatically enrolls custom mod region tags onto it too.

---

## Vanilla Utility Spell Template Cheat Sheet

Verified `/Game/...` paths from the shipping game you can use as `Template` (or patch under `UtilitySpells`):

| Spell | Cast style | Asset path |
| --- | --- | --- |
| **Windstep** *(default)* | Instant self-buff | `/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep` |
| **Surge** | Instant movement | `/Game/Gameplay/UtilityMagic/PerkSpells/Surge/USD_Surge.USD_Surge` |
| **Shadow Veil** | Instant buff | `/Game/Gameplay/UtilityMagic/PerkSpells/ShadowVeil/USD_ShadowVeil.USD_ShadowVeil` |
| **Vengeance** | Instant buff | `/Game/Gameplay/UtilityMagic/PerkSpells/Vengeance/USD_Vengeance.USD_Vengeance` |
| **Tempest Shield** | Instant buff | `/Game/Gameplay/UtilityMagic/PerkSpells/TempestShield/USD_TempestShield.USD_TempestShield` |
| **Home Teleport** | Instant channel | `/Game/Gameplay/UtilityMagic/PerkSpells/HomeTeleport/USD_HomeTeleport.USD_HomeTeleport` |
| **Access Personal Chest** | Instant utility | `/Game/Gameplay/UtilityMagic/PerkSpells/AccessPersonalChest/USD_AccessPersonalChest.USD_AccessPersonalChest` |
| **Fire Spirit** | Placed / summoned | `/Game/Gameplay/UtilityMagic/PerkSpells/FireSpirit/USD_FireSpirit.USD_FireSpirit` |
| **Bones to Peaches** | Placed AoE | `/Game/Gameplay/UtilityMagic/PerkSpells/BonestoPeaches/USD_BonesToPeaches.USD_BonesToPeaches` |
| **Cabbage Rain** | Placed AoE | `/Game/Gameplay/UtilityMagic/PerkSpells/CabbageRain/USD_CabbageRain.USD_CabbageRain` |
| **Detect Ore** | Instant radar | `/Game/Gameplay/UtilityMagic/PerkSpells/DetectOre/USD_DetectOre.USD_DetectOre` |
| **Summon Shelter** | Placed structure | `/Game/Gameplay/UtilityMagic/PerkSpells/SummonShelter/USD_SummonShelter.USD_SummonShelter` |

---

## Testing & Save Safety Checklist

1. **Check startup logs** (`[loaderLogging] spells = true`):
   - `[SPELLS][DECLARED]` confirms your JSON parsed with 0 schema errors.
   - `[SPELLS][NEW]` confirms each `NewSpell` built and prints its `PersistenceID`.
   - `[REGISTRY][UTILITY-SPELL][SUMMARY]` confirms `UtilitySpellDataSubsystem` enrolled all spells and verified network IDs.
   - `[REGISTRY][PERSISTENCE-PRUNER][READY]` reports `spells=<count>` (confirming SafeSave certification).
2. **Multiplayer parity:** Host, clients, and dedicated servers must install the same `spells/*.json(c)` files; RuneSchema publishes the `spells:NewSpells` fingerprint into network identity sync so mismatches are caught cleanly.
3. **Uninstalling a spell mod safely:** Because `UtilitySpellDataSubsystem` is certified at startup, SafeSave automatically prunes removed mod spell IDs from `SpellsUnlocked` and `SpellsNew`, and clears orphaned slots in the 48-slot `SelectedSpells` radial wheel back to `""` without shifting any of your other bound spells.
4. **Adding preview videos:** See [Recording & Associating Videos](bink-videos.md) for converting `.mp4` / `.gif` clips to `.bk2` for `Unlock.Video`.
