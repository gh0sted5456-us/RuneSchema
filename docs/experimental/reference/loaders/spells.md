---
channel: experimental
promote_to: reference/loaders/spells.md
---

!!! info "Experimental · 0.9.0.9"
    This guide describes the experimental branch. For the current public package, see
    [stable downloads](../../../CURRENT-RELEASE.md). [Experimental overview](../../index.md).

# Spells loader (UtilityMagic)

> **New to UtilityMagic modding?** Start with the step-by-step [Utility Spells How-To](../../modders/utility-spells.md) for copy-paste examples, vanilla template paths, and testing tips.

The `spells` loader registers utility spells (`UtilitySpellData`) and global `UtilityMagicSettings`
entries from `mods/<Mod>/spells/*.json(c)` at `GameInstanceInit`. It works alongside cooked
`NativeRegistries.UtilitySpells` assets in PAK mods and integrates with the Spellbook, skill
perks, radial spell wheels, multiplayer network identity sync, and character save cleanup.

## What JSON alone can do

| Goal | JSON only? | How |
| --- | --- | --- |
| Create a new utility spell cloned from a vanilla/cooked template | Yes | [`NewSpells`](#new-spells-from-json-newspells) builds `/Game/RuneSchema/<Mod>/Spells/USD_<Id>.USD_<Id>` and enrolls it into `UtilitySpellDataSubsystem`. |
| Unlock a new utility spell from a skill level (vanilla or `NewSkills`) | Yes | Add an [`Unlock`](#unlocking-a-spell-from-a-skill) block on the spell (auto-creates `SkillPerkData` + `SkillPerkModule_Spell` + `OwningPerk` back-link), or reference the spell path in `NewSkills.Perks[].Spell`. |
| Tune cooldown, rune cost, stamina cost, duration, or `OwningPerk` on existing spells | Yes | [`UtilitySpells`](#patching-existing-utility-spells-utilityspells). |
| Register spell combinations (`Spell1` + `Spell2` → `CombinationSpell`) | Yes | [`Combinations`](#spell-combinations-combinations) appends to `USC_UtilitySpellCombinations`. |
| Register custom detection spell highlight colors | Yes | [`DetectionFX`](#detection-fx-and-requirement-text) adds tags to `UtilityMagicSettings.TargetTagToDetectionSpellFXConfig`. |
| Register custom special-requirement failure messages | Yes | [`RequirementText`](#detection-fx-and-requirement-text) adds tags to `DA_UtilityMagic_SpecialRequirementsTagToText`. |
| Register a cooked `UtilitySpellData` from a PAK | PAK + Registry/Spells | List the asset in `registry/*.json` under `NativeRegistries.UtilitySpells` (and optionally tune or combine it in `spells/*.json`). |

## File location and lifecycle

Place one or more `.json` / `.jsonc` files under:

```text
RuneSchema/mods/<ModName>/spells/10-spells.jsonc
```

- **Phase:** `GameInstanceInit` (runs before `UtilitySpellDataSubsystem` enrollment and before `skills`/`SkillPerks` enrollment, so `NewSkills.Perks[].Spell` can reference JSON-created `NewSpells` paths).
- **Schema:** `docs/schemas/spells.schema.json`
- **Config toggle:** `[loaders] spells = true` (default) and `[loaderLogging] spells = false` in `settings.ini`.
- **Save safety:** RuneSchema snapshots `UtilitySpellDataSubsystem` at startup. When a mod is removed, SafeSave prunes unknown spell IDs from `GameProgress.Progress.SpellsUnlocked` and `GameProgress.Progress.SpellsNew`, and clears orphaned slots in `GameProgress.Spellcasting.SelectedSpells` back to `""` without shifting any remaining radial wheel slot positions.

---

## New spells from JSON (`NewSpells`)

Each entry under `NewSpells` is keyed by a short identifier (`1–48` ASCII letters, digits, or `_`).
RuneSchema builds a rooted `UtilitySpellData` at:

```text
/Game/RuneSchema/<ModName>/Spells/USD_<Id>.USD_<Id>
```

and enrolls it into `UtilitySpellDataSubsystem` with a deterministic 22-character `PersistenceID`
(unless you supply an explicit `PersistenceID`).

```jsonc
{
  "NewSpells": {
    "ArcaneRush": {
      "Name": "Arcane Rush",
      "Template": "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep",
      "Cooldown": 12.0,
      "CastType": "Instant",
      "AllowWhileFalling": true,
      "RuneCost": [
        { "Item": "/Game/Gameplay/Items/Runes/ITEM_Rune_Air.ITEM_Rune_Air", "Count": 2 }
      ],
      "StaminaCost": 15.0,
      "Duration": 6.0,
      "Effects": [
        {
          "Effect": "/MyMod/GameplayEffects/GE_ArcaneRush.GE_ArcaneRush_C",
          "Target": "SpellOwner",
          "Trigger": "Immediate",
          "RemoveOnShutdown": true
        }
      ],
      "Unlock": {
        "Skill": "/Game/Gameplay/Character/Player/Skills/SKILL_Magic.SKILL_Magic",
        "Level": 10,
        "Description": "Channel air runes for a burst of speed."
      }
    }
  }
}
```

### Module behavior: cloning vs rebuilding

- **Template cloning (default):** If you omit behavior module fields (`Effects`, `UtilitySpellClass`, `BlueprintGraphClass`, `SpawnActor`, `SpawnVFX`) and leave `ReplaceModules` as `false`, the new spell inherits the template's runtime modules (duplicating any module before mutating so the template is never altered) and applies any `RuneCost`, `StaminaCost`, `Duration`, or `CastXPEvent` overrides.
- **Clean module rebuild:** Setting `ReplaceModules: true` or supplying any of `Effects`, `UtilitySpellClass`, `BlueprintGraphClass`, `SpawnActor`, or `SpawnVFX` builds a fresh `Modules` list containing only the modules declared in JSON.

### Supported `NewSpells` fields

| Field | Type | Notes |
| --- | --- | --- |
| `Name` | string (required, 1–64) | Written to `SpellDisplayName`. |
| `Template` | object path | Cooked `UtilitySpellData` to clone. Default: `USD_Windstep`. |
| `PersistenceID` / `InternalName` | string | Deterministic defaults generated from `<ModName>` and `<Id>` if omitted. |
| `SpecialRequirementsText` | string (1–256) | Shown when special requirements fail. |
| `Icon` / `TagIcon` | texture object path | Written to `SpellIcon` / `SpellTagIcon`. |
| `Cooldown` | number (`0–3600`) | Written to `CooldownDuration`. |
| `CastType` | enum string | `"Instant"`, `"Placed"`, `"Aimed"`, or `"AllowMovementThenCastInstant"`. |
| `NeedsUnlocking` | boolean | Written to `bNeedsUnlocking` (defaults to `true` when `Unlock` is present). |
| `AllowWhileFalling`, `BlockInventoryDuringCast`, `ContinuouslyCast` | boolean | `DominionSpellData` flags. |
| `CenterOnCaster`, `AlwaysPlaceOnSurface`, `RotateVisualizationWithAim` | boolean | Placement behavior flags. |
| `PlacementActorClass` | class path (`..._C` or `/Script/...`) | `UtilitySpellPlacementVisualizer` class for placed/aimed spells. |
| `PlacementAdjustment` | enum string | `"None"`, `"Distance"`, `"Rotation"`, or `"Scale"`. |
| `MaxPlacementDistance`, `DistanceAboveGround` | number | Placement camera range override and vertical offset. |
| `BlockingTags`, `NotifyFailedSpecialRequirements` | string[] | Gameplay tag lists. |
| `OwningPerk` | object path | Existing `SkillPerkData` (mutually exclusive with `Unlock`). |
| `Unlock` | object | Auto-creates a `SkillPerkData` unlock entry (see below). |
| `ReplaceModules` | boolean | Force clean rebuild of `Modules`. |
| `RuneCost` | `[{ Item, Count }]` | Writes `SpellModule_CostItems` (`[]` removes item cost). |
| `StaminaCost` | number (`0–10000`) | Writes `SpellModule_CostStamina` (`0` removes stamina cost). |
| `Duration` | number (`0.05–3600`) | Writes `SpellModule_ExpireAfterDuration`. |
| `CastXPEvent` | `{ DataTable, RowName }` | Writes `SpellModule_Cast.CastXpEvent`. |
| `Effects` | array (1–8) | Class path string or `{ Effect, Target, Trigger, IgnoreOwner, RemoveOnShutdown, RemoveSameBeforeApply }`. |
| `UtilitySpellClass` | class path | `SpellModule_UtilityMagic` (`UtilitySpell` subclass). |
| `BlueprintGraphClass` | class path | `SpellModule_Blueprint` (`SpellModuleBlueprintGraph` subclass). |
| `SpawnActor` | `{ ActorClass, Attach?, UseTargetTransform?, Lifespan? }` | `SpellModule_SpawnActor` (or `SpellModule_SpawnActorAsync` when `Lifespan > 0`). |
| `SpawnVFX` | `{ ActorClass, BlockExpiration? }` | `SpellModule_SpawnVFX`. |

---

## Unlocking a spell from a skill

The Spellbook groups utility spells by `UtilitySpellData.OwningPerk -> PerkUnlockInfo.AssociatedSkill`.
RuneSchema wires `OwningPerk` automatically in three ways:

1. **`Unlock` block on a `NewSpell`:** RuneSchema creates `/Game/RuneSchema/<Mod>/Spells/PERK_Spell_<Id>.PERK_Spell_<Id>` with `SkillPerkModule_Spell`, sets `UtilitySpellData.OwningPerk`, enrolls the perk into `SkillPerkSubsystem`, and refreshes the per-skill perk index. `Unlock.Video` supports Bink `.bk2` preview videos (see [Bink Videos How-To](../../modders/bink-videos.md)).
2. **`NewSkills.Perks[].Spell` in `skills/*.json`:** When a JSON skill perk references any `UtilitySpellData` (cooked or JSON), RuneSchema automatically sets `UtilitySpellData.OwningPerk` to that perk if currently unset.
3. **Cooked `NativeRegistries.SkillPerks`:** When a cooked mod perk contains a `SkillPerkModule_Spell` pointing to a `UtilitySpellData` whose `OwningPerk` is null, RuneSchema automatically back-links `OwningPerk` after enrollment.

---

## Patching existing utility spells (`UtilitySpells`)

Modify vanilla or cooked mod `UtilitySpellData` assets without re-cooking them:

```jsonc
{
  "UtilitySpells": {
    "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep": {
      "Cooldown": 6.0,
      "RuneCost": []
    }
  }
}
```

Supported patch keys: `Name`, `SpecialRequirementsText`, `Icon`, `TagIcon`, `Cooldown`,
`NeedsUnlocking`, `AllowWhileFalling`, `BlockInventoryDuringCast`, `OwningPerk`, `RuneCost`,
`StaminaCost`, and `Duration`.

---

## Spell combinations (`Combinations`)

Append spell combinations to `UtilityMagicSettings.SpellCombinations`
(`/Game/Gameplay/UtilityMagic/USC_UtilitySpellCombinations.USC_UtilitySpellCombinations`):

```jsonc
{
  "Combinations": [
    {
      "Spell1": "/Game/Gameplay/UtilityMagic/PerkSpells/FireSpirit/USD_FireSpirit.USD_FireSpirit",
      "Spell2": "/Game/Gameplay/UtilityMagic/PerkSpells/Windstep/USD_Windstep.USD_Windstep",
      "CombinationSpell": "/Game/RuneSchema/MyMod/Spells/USD_ArcaneRush.USD_ArcaneRush",
      "TransformType": "Midpoint"
    }
  ]
}
```

`TransformType` accepts `"ExistingSpell"` (default), `"NewSpell"`, `"Midpoint"`,
`"TypeOfSpell1"`, or `"TypeOfSpell2"`.

---

## Detection FX and requirement text

Register tags directly into `UtilityMagicSettings`:

```jsonc
{
  "DetectionFX": {
    "Detection.MyCustomOre": {
      "Color": [0.15, 0.85, 1.0, 1.0],
      "DepthStencilValue": 2
    }
  },
  "RequirementText": {
    "UtilityMagic.SpecialRequirement.CustomFocus": "Requires an Attuned Focus equipped."
  }
}
```

- `DetectionFX` writes into `UtilityMagicSettings.TargetTagToDetectionSpellFXConfig`.
- `RequirementText` writes into `DA_UtilityMagic_SpecialRequirementsTagToText.TagToTextMap`.

## Custom regions and placement visualizers

For custom regions registered with `RegionBridge`, RuneSchema automatically enrolls region tags
into `PermittedLocationTagsForPlacement` on **all** `UtilitySpellPlacementVisualizer` subclasses
(both `SpellPlacementVisualizer_BuildStructure` and any custom cooked placement visualizers).
