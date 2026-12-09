# Skills loader

The `skills` loader adds skills to Dragonwilds, either from a mod's own cooked
PAK or, with [`NewSkills`](#new-skills-from-json), from JSON alone, and awards
them XP from game events. A skill enrolled this way behaves like the
game's own add-on skills (Fishing, Agility):

- every character gets a record for it when the character is built, new and existing;
- it appears in the Skills panel with its icon and level;
- it counts toward total level;
- its XP is saved under its `PersistenceID`.

The game does not award XP to a new skill by itself. Each skill names the game
functions that should award XP (its XP sources).

## What JSON alone can do

| Goal | JSON only? | How |
| --- | --- | --- |
| Add a new skill | Yes | [`NewSkills`](#new-skills-from-json) builds it at startup. Or cook a `SkillData` into the mod's PAK and list it under [`Skills`](#skills-file). |
| Award XP to a new skill from game events | Yes | `XPSources` under `Skills` or `NewSkills`. |
| Give a new skill a share of another skill's XP | Yes | `XPFromSkills` under `NewSkills`. |
| Award extra XP to one of the game's own skills | Yes | `XPSources` under [`GameSkills`](#edit-a-game-skill). |
| Change a game skill's name, description, icon, max level or XP curve | No | Not supported by this loader. See [Limits](#limits). |
| Add perks to a game skill | No | Cook a `SkillPerkData` whose `PerkUnlockInfo.AssociatedSkill` is the game skill (see [Perks and triggers](#perks-and-triggers)). |
| Bring back Defence, Herblore or Thieving | No | Cook mod-owned copies; see the [example mod](https://github.com/gh0sted5456-us/RuneSchema/tree/experimental/docs/examples/RetiredSkills). |

## Step-by-step workflow

1. Cook one `SkillData` asset per skill into the mod's PAK, at a path inside the
   mod's own mount (see [Cooked SkillData](#cooked-skilldata)).
2. Put the PAK in `RuneSchema/mods/<Mod>/paks/` and enable the mod.
3. Add `RuneSchema/mods/<Mod>/skills/10-skills.jsonc` that lists each skill and
   its XP sources (see [Skills file](#skills-file)).
4. Start the game and check the log (see [Check it in the log](#check-it-in-the-log)).
5. Find the game function for each XP source with the
   [skill probe](#find-the-function-for-an-xp-source), then add it and test it.

The loader is on by default. `loaders.skills = false` in `settings.ini` turns it
off; declared skills are then not enrolled. Changes apply after a restart.

## Cooked SkillData

Cook a `/Script/Dominion.SkillData` asset for each skill.

| Field | Value |
| --- | --- |
| Object path | Inside the mod's mount: `/<Mod>/...` or `/Game/Mods/<Mod>/...`. The mod folder name must match. Paths under the game's own content are refused. |
| `PersistenceID` | Unique and permanent. Saves store XP under it. |
| `InternalName` | Unique, for example `skill_defence`. |
| `SkillType` | Any value. RuneSchema gives every mod skill its own `ESkill` value at startup (see [ESkill values](#eskill-values)), so mods do not need to coordinate numbers. |
| `MaxLevel` | The level cap, for example 99. The skills file can override it. |
| `Icon`, `BackgroundIcon`, `TagIcon`, `Symbol` | Soft references. They may point at the game's existing textures. |
| `Name`, `FlavourText`, text fields | Shown in the Skills panel. |
| `bSoftDeleted` | False, and no `MigrationDataAsset`. Retired or migrating assets are refused. |

Values the game uses only for its own skills, such as `DamageXPEvent`,
`MinorPerkConfigs` and `TrimmedCapeRecipe`, are optional. Perks are separate
cooked assets; see [Perks and triggers](#perks-and-triggers).

## Skills file

```jsonc title="RuneSchema/mods/RetiredSkills/skills/10-retired-skills.jsonc"
{
  "Skills": {
    "/RetiredSkills/Skills/SKILL_Defence.SKILL_Defence": {
      "PersistenceID": "JOeGVO8aVUaGeZK7DwsDMA",
      "InternalName": "skill_defence",
      "MaxLevel": 99,
      "XPSources": [
        {
          "Id": "block",
          "Function": "/Script/Dominion.SomeCombatComponent:OnSuccessfulBlock",
          "XP": 12,
          "Subject": "Self",
          "Where": { "bWasBlocked": true },
          "CooldownSeconds": 0.5
        }
      ]
    }
  }
}
```

The `Function` above is a placeholder. Use the function the probe finds.

A file holds any combination of these sections; at least one is required.
`$Comment` (a string) is allowed in every object.

| Section | Meaning |
| --- | --- |
| `Skills` | The mod's own cooked skills, enrolled as new skills. Up to 256 per file. |
| `GameSkills` | Extra XP sources for the game's own skills. 1 to 64 per file. See [Edit a game skill](#edit-a-game-skill). |
| `Perks` | Trigger rules for the mod's own cooked perks. See [Perks and triggers](#perks-and-triggers). |
| `SpellXP` | Spell-damage XP switches. See [Spell XP while an item is worn](#spell-xp-while-an-item-is-worn). |

Each entry under `Skills` is keyed by a full cooked `SkillData` object path
(`/Mount/Path/Asset.Asset`) inside the mod's own mount: `/<Mod>/...` or
`/Game/Mods/<Mod>/...`.

| Field | Required | Meaning |
| --- | --- | --- |
| `PersistenceID`, `InternalName` | No | Checks against the cooked asset: 1–128 visible characters, no spaces. A mismatch refuses that skill. |
| `MaxLevel` | No | 1–200. Overrides the cooked `MaxLevel` before enrollment. |
| `SkillType` | No | 1–255. A fixed `ESkill` value for this skill. Leave it out unless something needs a known number; a value another skill already has refuses this skill. See [ESkill values](#eskill-values). |
| `XPSources` | No | Up to 32 sources per skill. |

Each XP source:

| Field | Required | Meaning |
| --- | --- | --- |
| `Id` | Yes | 1–96 letters, digits, `_` or `-`; unique within the skill. |
| `Function` | Yes | Full function path: `/Script/Pkg.Class:Function` or `/Game/.../Class_C:Function`. |
| `XP` | Yes | 1–1,000,000 per award. |
| `Subject` | No | `Self` (default): the object the function ran on. Or the name of an object parameter, such as `Instigator`. It must lead to a player. |
| `Where` | No | Up to 8 parameter values that must match: `true`/`false`, an integer (also enum values), or a name/string of up to 128 characters. Parameter names are letters, digits, `_` or `-`. |
| `CooldownSeconds` | No | 0–3600. Minimum time between awards from this source for one player. |

A skill path, `PersistenceID` or `InternalName` can be declared only once
across all enabled mods. A second declaration refuses that whole file.

<a id="new-skills-from-json"></a>

## New skills from JSON

`NewSkills` defines a skill with no cooked asset. At startup, before cooked mod
skills enroll, RuneSchema builds each one as a copy of a template `SkillData`
(the game's Magic unless `Template` says otherwise), at
`/Game/RuneSchema/<Mod>/Skills/SKILL_<Name>`. It then enrolls it exactly like a
cooked mod skill: its own [ESkill value](#eskill-values), a record on every
character, the Skills panel, total level, XP sources and saving.

```jsonc title="RuneSchema/mods/SpiritMod/skills/10-spiritcraft.jsonc"
{
  "NewSkills": {
    "Spiritcraft": {
      "Name": "Spiritcraft",
      "Description": "Bind the spirits of the land.",
      "MaxLevel": 99,
      "Icons": {
        "Icon": "/Game/Art/UI/Skills/Icons/T_Notification_Skill_Magic.T_Notification_Skill_Magic"
      },
      "PersistenceID": "SpiritMod-Spiritcraft-1",
      "XPFromSkills": [
        { "Skill": "/Game/Gameplay/Character/Player/Skills/SKILL_Mining.SKILL_Mining", "Share": 0.5 }
      ]
    }
  }
}
```

The name (`Spiritcraft`) is 1–48 letters, digits or `_`, and the mod folder name
must be letters, digits or `_` too, because both become part of the path.

| Field | Required | Meaning |
| --- | --- | --- |
| `Name` | Yes | Shown in the Skills panel. Up to 64 characters. |
| `Description` | No | The skill's flavour text. Up to 1024 characters. |
| `HowToLevel` | No | The Skills panel line under the icon (for Magic: "Defeat enemies with magic to level this skill"). Up to 256 characters. Default: `Description`. The template's own texts are never kept. |
| `MaxLevel` | No | 1–200, default 99. |
| `Icons` | No | `Icon`, `Background`, `Tag`, `Symbol`: cooked texture object paths (the game's, or another mod's PAK). One that does not load keeps the template's, with a warning. |
| `Template` | No | A cooked `SkillData` to copy. Default: the game's Magic. Sounds, text formats and the other fields the game reads start from it. Its perk bands, damage XP event, skillcape recipe and modifier attributes are not copied. |
| `PersistenceID` | No, recommended | Saves keep the skill's XP under it. Default: a stable value derived from the mod folder and skill name, so renaming either one starts a new skill; write it explicitly to be safe. |
| `InternalName` | No | Default `skill_<mod>_<name>` in lower case. |
| `SkillType` | No | A fixed [ESkill value](#eskill-values); normally assigned. |
| `XPSources` | No | As for [`Skills`](#skills-file). |
| `XPFromSkills` | No | Up to 16 `{ "Skill": <SkillData path>, "Share": <number> }`: when the player gains XP in that skill (a game or cooked skill), this one gains `Share` times as much, on the host. Fractions carry over to the next gain. |

| `Perks` | No | Up to 64 perks; see below. |
| `MinorPerks` | No | Per-level stat rows; see below. |
| `MenuAfter` | No | A `SkillData` path: the skill is listed right after that skill in the Skills menu. A skill not in the game's menu order list (Farming, Fishing, Agility, other mod skills) places it at the end of the ordered skills. Without it, the skill comes after them. |

A `PersistenceID`, `InternalName` or path can be declared only once across all
enabled mods, the same as cooked skills.

### Perks of a JSON skill

```jsonc
"Perks": [
  { "Id": "SpiritSight", "Level": 1, "Name": "Spirit Sight", "Description": "Sense the hidden.",
    "Effects": [ "/Game/Gameplay/GameplayEffects/Skills/Ranged/GE_HuntersSense.GE_HuntersSense_C" ] },
  { "Id": "Echo", "Level": 10, "Name": "Echo",
    "Triggers": [ { "Id": "echo", "Function": "…", "Action": { "Type": "ApplyEffect", "Effect": "…_C" } } ] }
]
```

Each perk is built at startup as a `SkillPerkData` at
`/Game/RuneSchema/<Mod>/Skills/PERK_<Skill>_<Id>` and enrolled like a cooked
perk: it shows in the skill's row of the Skills panel and unlocks at `Level`.

| Field | Required | Meaning |
| --- | --- | --- |
| `Id` | Yes | 1–48 letters, digits or `_`, unique within the skill. |
| `Level` | Yes | 1 to the skill's `MaxLevel`. |
| `Name` | Yes | Up to 64 characters. |
| `Description` | No | Up to 1024 characters. |
| `Icon` | No | A cooked texture; default: the game's generic ability icon. One that does not load also falls back to it. |
| `Video` | No | Optional perk usage video (`USkillPerkData::PerkUsageVideo`): a cooked `UBinkMediaPlayer` path or mod-relative `.bk2` file (`Looping` defaults to `true`, `Sound` to `None`). See [Bink videos](../../modders/bink-videos.md). |
| `Effects` | No | Up to 8 cooked gameplay effect classes (`…_C`), applied while the perk is unlocked (the game's `SkillPerkModule_GameplayEffect`). |
| `Spell` | No | A cooked `UtilitySpellData` the perk grants (`SkillPerkModule_Spell`). |
| `Recipes` | No | Up to 16 cooked recipes the perk unlocks (`SkillPerkModule_Recipes`). |
| `Triggers` | No | RuneSchema [perk triggers](#perks-and-triggers), as for cooked perks. |
| `PersistenceID`, `InternalName` | No | Default: derived from the mod, skill and perk names. |

A perk that cannot be built (for example an effect class that does not exist)
is left out with a warning; the skill and its other perks still enroll.

### Minor-perk bands

```jsonc
"MinorPerks": {
  "Effect": "/Game/Gameplay/GameplayEffects/PerksV2/GE_PerkV2_Mining_MiningCriticalHits.GE_PerkV2_Mining_MiningCriticalHits_C",
  "Bands": [
    { "To": 25, "Amount": 0.01, "Text": "+1% critical hit chance when mining" },
    { "To": 99, "Amount": 0.03, "Text": "+3% critical hit chance when mining" }
  ]
}
```

The Skills panel's per-level rows, like the game's own skills have. Each band
is an instance of `Effect` (a cooked gameplay effect class) owned by the skill,
with its `Data.AmountToModify` set to `Amount`, active up to level `To`. `To`
must rise from band to band and stay within `MaxLevel`; up to 20 bands. `Image`
(optional) is the rows' icon; default: the skill's `Tag` icon, else its `Icon`,
else the generic ability icon. Bands that cannot be built leave the skill
without them, with a warning.

Host, clients and dedicated servers build the same skills from the same files,
in mod and name order, so they agree on every skill's network ID and ESkill
value. The list is part of the network identity fingerprint
(`skills:NewSkills`), so a peer with different files is reported.

What still needs a cooked asset:

- new art: icons must point at cooked textures;
- new behaviour: effects, abilities, spells, animations or Blueprint logic;
- skillcapes, items and recipes;
- XP from rows of the game's own XP-event tables (they name a cooked skill); use
  `XPSources` or `XPFromSkills` instead;
- translations: names and descriptions are plain text.


<a id="eskill-values"></a>

## ESkill values

Every skill has a `SkillType` (`/Script/Dominion.ESkill`). The game looks a
skill's perk list up by this value and takes the first skill that has it, so two
skills that share a value show each other's perks. RuneSchema therefore gives
each mod skill (from `Skills` and from `NativeRegistries.Skills`) its own value
at startup, before any of them enrolls:

1. a pinned `SkillType` from the skills file is used if no other skill has it;
   otherwise that skill is refused;
2. otherwise the cooked value is kept if it is not 0 and no game skill or
   earlier mod skill has it. A copy that keeps the `PersistenceID` of the
   game's own unregistered skill with that value goes first: the RetiredSkills
   copies of Defence, Herblore and Thieving keep 6, 7 and 12 even when another
   mod also cooked a copy of Defence;
3. otherwise the skill gets the smallest free value from 17, the first past the
   game's `ESkill_MAX`.

Mods are taken in owner and `PersistenceID` order, so the same set of mods
always gives the same values. Up to 239 mod skills fit (17–255). New values are
also named in the enum (`ESkill::<asset name without SKILL_>`) and `ESkill_MAX`
moves past them, so Blueprint and menu text shows a name.

The value is not saved (saves keep XP under `PersistenceID`) and is not sent over
the network, so it may differ between versions or mod sets without affecting
saves. A game-logic check for one of the game's own skills (for example "is this
a Mining tool") never matches a value of 17 or more. The evidence is in
[Native skill registration investigation](../../SKILL-REGISTRY.md#eskill-audit).

The enum loader still refuses `ESkill`; declare the skill here instead.

## Edit a game skill

`GameSkills` adds XP sources to a skill the game already registers: the base
skills and the add-on skills such as Fishing and Agility. It needs no PAK.

```jsonc title="RuneSchema/mods/ArtisanRepairs/skills/10-artisan-repairs.jsonc"
{
  "GameSkills": {
    "/Game/Gameplay/Character/Player/Skills/SKILL_Artisan.SKILL_Artisan": {
      "$Comment": "Extra Artisan XP when a repair finishes",
      "XPSources": [
        {
          "Id": "repair",
          "Function": "/Script/Dominion.SomeRepairComponent:OnRepairFinished",
          "XP": 20,
          "CooldownSeconds": 2
        }
      ]
    }
  }
}
```

The path and `Function` above are examples. Check the skill's path with the
[skill probe](#find-the-function-for-an-xp-source) or the `[SKILLS][PERKLAYOUT]`
dump, and use the function the probe finds.

- Each entry takes only `XPSources` (1 to 32, the same fields as above).
  `MaxLevel`, `PersistenceID` and `InternalName` are refused: the game's skill
  is not enrolled again or changed.
- The game's own XP for the skill is unchanged; these sources add to it, and
  awards stop at the skill's max level as usual.
- Paths in the mod's own mount belong under `Skills`. Retired skills under
  `DeprecatedSkills/` are refused, because no character has a record for them.
- Several mods can add sources to the same game skill. One mod lists a game
  skill in only one file.
- Removing the mod only removes the extra sources. Saved XP stays, since the
  skill is still the game's.

### How an award works

When the function runs, the loader checks `Where`, then finds the player:

- a component leads to its actor;
- a pawn leads to its controller;
- another actor leads to its owner.

If that ends at a player controller, the award is applied on the host or
single-player game:

1. XP is added to the player's record for the skill.
2. XP is capped at the skill's max level, using the game's XP curve.
3. The game is notified the same way the character sheet does it, so the panel updates.

The game saves progression as usual. NPCs and non-player objects never earn XP.

The loader sees functions that run through Unreal's ProcessEvent: Blueprint
events, RPCs and functions called from Blueprint. A native function that only
C++ calls is not visible. If a source never fires, choose a Blueprint or RPC
function from the probe's list.

## Perks and triggers

Perks are cooked `SkillPerkData` in the mod's PAK. List them under
`NativeRegistries.SkillPerks` in a [cooked declaration](../../COOKED-PAK-REGISTRY-MANIFEST.md).
While this loader is enabled they enroll after all skills, the log shows
`[SKILLS][PERKS-ENROLLED]`, and they unlock by skill level through
`PerkUnlockInfo`. Perks are not saved in character data, so removing them
cannot block a load.

The game lists each skill's perks once, before mod perks enroll. RuneSchema
then adds the enrolled perks to that list under their
`PerkUnlockInfo.AssociatedSkill`, so they show in the Skills panel and unlock
with the skill's level. The log shows `[SKILLS][PERK-INDEX] added N perks`.

A perk's own modules (spells, effects) work as in the game. Under `Perks`, you can also assign a `Video` (cooked `UBinkMediaPlayer` path or mod-relative `.bk2`, written to `USkillPerkData::PerkUsageVideo`) and/or add trigger rules:

```jsonc
{
  "Perks": {
    "/RetiredSkills/Perks/Defence/PERK_ShieldOnBlock.PERK_ShieldOnBlock": {
      "Triggers": [
        {
          "Id": "shield-on-block",
          "Function": "/Game/Gameplay/Character/Components/BP_Components_Skill.BP_Components_Skill_C:BP_OnSkillXPChanged",
          "Where": { "SkillData": "/RetiredSkills/Skills/SKILL_Defence.SKILL_Defence" },
          "Chance": 0.25,
          "CooldownSeconds": 10,
          "Targets": "Nearby",
          "Radius": 15,
          "Action": { "Type": "ApplyEffect", "Effect": "/RetiredSkills/Effects/GE_Shield.GE_Shield_C" }
        }
      ]
    }
  }
}
```

Perk paths must be the mod's own cooked `SkillPerkData`, up to 256 per file,
each with up to 16 triggers. A perk's `PerkUnlockInfo.AssociatedSkill` may be
one of the game's skills, so a cooked perk can extend a game skill.

| Field | Required | Meaning |
| --- | --- | --- |
| `Id`, `Function`, `Where`, `Subject`, `CooldownSeconds` | `Id`, `Function` | As for [XP sources](#skills-file). `Where` also matches object parameters by full path, so `BP_OnSkillXPChanged` with `SkillData` fires when that skill gains XP (for example from the game's block, parry or stealth XP events). |
| `Chance` | No | Greater than 0, up to 1 (default 1). |
| `Targets` | No | `Self` (default), `Nearby` (the player and other players within `Radius`) or `Others` (only the others). |
| `Radius` | For `Nearby`/`Others` | Metres, up to 100. |
| `Action` | Yes | What happens; see below. |

Actions:

| `Type` | Fields | Effect |
| --- | --- | --- |
| `ApplyEffect` | `Effect`: a `DominionGameplayEffectData` class path ending in `_C`. Optional `EndOn`: `["Attack"]`, `["DamageTaken"]` or both | Applied through the game's own gameplay-effect component. Its duration, stacking and modifiers come from the effect. Use effects for damage multipliers, stealth or invisibility attributes, and shields. With `EndOn`, the effect is removed as soon as that player attacks or takes damage, for example to break stealth in combat. |
| `RemoveEffect` | `Effect`: a class path ending in `_C` | Removes that effect from the targets, but only instances a trigger applied with `EndOn`. Effects from other sources are never removed. |
| `GrantItem` | `Item`, `Count` (1–999, default 1) | Added to the player's inventory if there is room. |
| `GrantXP` | `Skill`, `XP` (1–1,000,000) | XP for that skill (the mod's or the game's), capped at its max level. |

A trigger runs only on the host, and only for a player whose level in the
perk's `PerkUnlockInfo.AssociatedSkill` has reached its `RequiredSkillLevel`.
Each trigger logs its first application and each distinct failure once, under
`[SKILLS][PERK]`.

Casting a spell is not a trigger action. Give the perk a cooked spell module,
or make an effect that does what the spell does.

## Spell XP while an item is worn

Spell damage normally earns Magic XP through one game-wide XP event. A
`SpellXP` rule makes it earn your skill's XP instead, but only while the
player wears one of your mod's items:

```jsonc
{
  "SpellXP": [
    {
      "Id": "shadow-spells",
      "WhileEquipped": ["/Game/Mods/Shadowmancer/Items/ITEM_ShadowHood.ITEM_ShadowHood"],
      "XPEvent": {
        "DataTable": "/Game/Mods/Shadowmancer/Data/DT_ShadowSpellXP.DT_ShadowSpellXP",
        "RowName": "SpellDamage"
      }
    }
  ]
}
```

- Both the items and the table must be your mod's own cooked assets. Cook the
  table with the same row type as the game's spell XP table
  (`DT_XPEvents_SpellDamage`). The row decides which skill earns the XP and how much.
- Before each spell cast, RuneSchema checks what the caster wears. With a
  listed item on, their spell-damage XP uses your row; with none, the game's
  own row comes back. The game then awards the XP as usual, so level-ups and
  the Skills panel behave normally.
- A rule lists 1 to 64 items, and a file can have up to 32 rules with unique
  `Id`s. `RowName` is 1–128 visible characters, no spaces. Several rules may
  use the same XP event.
- The first rule with a worn item wins. It is decided on the host.
- The log shows `[SKILLS][SPELL-XP] N rule(s) …` at startup and, once per
  rule, `SpellXP: <Mod>:<Id>: spell-damage XP uses … while … is worn`. A table
  that isn't loaded, a missing row or a different row type is logged as
  `spell XP switch failed: <reason>`, and the game's row stays in use.

## Find the function for an XP source

On UE4SS v4, Lua cannot list game functions, so RuneSchema lists them itself.
In `settings.ini`, set `skillFunctionWatch` to comma-separated words, for
example `Block,Parry,Stealth,Harvest,Loot,Brew,Consume`, set `skills = true` under
`[loaderLogging]`, and restart. Without the second setting the watch isn't installed, and
the log says so in one line.

- RuneSchema logs every game function whose name or native class name matches
  (a class name such as `SkillPerkSubsystem` lists all of its functions), plus every function
  of a Blueprint class whose name matches. Other mods' content under `/Game/Mods/` is
  left out, and each word gets its own share of the 300-function limit. The normal
  log gets one line with the count and a few names
  (`[SKILLS][WATCH] skillFunctionWatch is on: watching 34 functions …`). The full list,
  one `[SKILLS][WATCH] Watching /Script/Dominion.SomeComponent:SomeFunction` line per
  function, is logged at Verbose level.
- While you play, the first 20 calls of each are logged with their parameters:
  `[SKILLS][WATCH] Called … on … (#1) params={…}`. The parameters show which
  `Where` values tell a success from a failure.
- Only calls through ProcessEvent are visible (Blueprint events, RPCs,
  Blueprint-callable functions), which is also what XP sources and triggers can hook.

Clear the setting when you are done.

The read-only Lua skill probe in `tools/skill-probe` still logs skills, records and the
registry, but its own function finder lists nothing on UE4SS v4.

## Check it in the log

| Line | Meaning |
| --- | --- |
| `[SKILLS][DECLARED] owner='<Mod>' file='…' skills=N game_skills=G xp_sources=M …` | The file was read. |
| `[SKILLS][REJECTED] owner='<Mod>' file='…': <reason>` | The file was refused as a whole. |
| `[SKILLS][REJECTED] owner='<Mod>' skill='…': <reason>` | One skill was refused at enrollment, for example an unresolved path or an identity mismatch. |
| `[SKILLS][SKILLTYPE] owner='<Mod>' skill='…' SkillType N (kept / assigned, cooked C / pinned)` | The skill's [ESkill value](#eskill-values). |
| `[SKILLS][SKILLTYPE] N mod skill(s) have their own ESkill value; A name(s) added to ESkill, ESkill_MAX is M.` | Every mod skill has a value of its own. |
| `[SKILLS][SKILLTYPE] owner='<Mod>' skill='…' refused: <reason>` | Its pinned value is taken (or no value is left); that skill is not enrolled. |
| `[SKILLS][SKILLTYPE] ESkill values were not assigned: <reason>` | The game changed; skills keep their cooked values and enroll as before. |
| `[SKILLS][NEW] owner='<Mod>' skill='…' built from <template> (PersistenceID …)` | A `NewSkills` skill was built; it enrolls next. |
| `[SKILLS][NEW] N of M JSON skill(s) built.` | Summary of `NewSkills`. |
| `[SKILLS][NEW] perk '…' built (level L, effects E, spell S, recipes R, triggers T).` | A JSON perk was built. |
| `[SKILLS][NEW] owner='<Mod>' skill='…' perk '…' was not built: <reason>` | That perk is left out. |
| `[SKILLS][PERKS-ENROLLED] owner='<Mod>' JSON perks=N of M built` | JSON perks are in the game's perk registry. |
| `[SKILLS][NEW] skill '…': N minor-perk band(s) from <effect>.` | `MinorPerks` were built. |
| `[SKILLS][MENU] N JSON skill(s) placed in the Skills menu order (M entries).` | `MenuAfter` was applied. |
| `[SKILLS][MENU] … was not changed: <reason>` / `MenuAfter '…' is not a loaded skill` | The skill stays in the default place. |
| `[SKILLS][NEW] owner='<Mod>' skill='…' was not built: <reason>` | That JSON skill is not enrolled. |
| `[SKILLS][NEW] … Icon '…' is not a loaded texture; the template's icon is kept.` | Check the texture path. |
| `[SKILLS][ENROLLED] owner='<Mod>' skills=N of M declared` | Skills are in the game's skill registry. |
| `[SKILLS][XP] Watching N game functions for M XP sources, S XP shares and K perk triggers.` | XP sources (including `GameSkills`) and `XPFromSkills` shares are active. |
| `[SKILLS][PERK] <Mod>:<skill>:from:<path>: first shared award applied (+XP, now X)` | The first `XPFromSkills` award worked. Later awards are not logged. |
| `[SKILLS][XP] <Mod>:<skill>:<source>: first award applied (+XP, now X)` | The first award from that source worked. Later awards are not logged. |
| `[SKILLS][XP] <Mod>:<skill>:<source>: the player has no record for this skill …` | The skill is not registered, so the award did nothing. Logged once. |
| `[SKILLS][XP] <Mod>:<skill>:<source>: award failed: <reason>` | Logged once per reason. |
| `[SKILLS][PERK-INDEX] added N perks (M new skills) …` | Mod perks were added to the game's per-skill perk list. |
| `[SKILLS][PERK] perk index: mod perks are missing from the Skills panel: <reason>` | The list could not be updated, for example after a game update changed it. Triggers still work. |

## Multiplayer and removal

Hosts and clients need the same mods so each skill has the same network ID.
Awards happen on the host; clients receive the updated records.

If a skill is no longer registered (its mod was removed, disabled or failed
to load), the game refuses to load any character whose save still lists that
skill's `PersistenceID`. RuneSchema prevents this. Before a character loads, it
drops saved skill entries with no registered skill, and logs each one with its
XP under `[PERSISTENCE-PRUNER]`.

It does this only when the skill registry is certified:

- SkillSubsystem was read completely, with at least the game's 12 skills;
- no declared skill failed to enroll this session;
- the skill is not still pending.

Otherwise the entries are left alone. The bundled [RSSaves](../../RSSAVES.md#removed-mods)
plugin keeps the dropped XP with the character, and the XP comes back when the
skill is registered again. Perks are not saved; they follow the skill's level.

## Limits

- Perks: see [Perks and triggers](#perks-and-triggers).
- A game skill's name, description, icon, max level and XP curve cannot be
  changed from the skills file. `GameSkills` only adds XP sources.
- The Skills menu order list is not part of the loader.
- XP is added directly to the record, not through the game's XP events, so the
  game's own XP pop-ups or level-up effects may not play. Test this per skill.
- `NativeRegistries.Skills` in a [cooked declaration](../../COOKED-PAK-REGISTRY-MANIFEST.md)
  also enrolls skills while this loader is enabled; it has no XP sources.

See the [example mod](https://github.com/gh0sted5456-us/RuneSchema/tree/experimental/docs/examples/RetiredSkills)
and the [probe results](../../SKILL-REGISTRY.md) that this loader is built on.
