---
channel: experimental
promote_to: SKILL-REGISTRY.md
---

!!! info "Experimental · 0.8.1.0"
    This guide describes the experimental branch. For the current public package, see
    [stable downloads](../CURRENT-RELEASE.md). [Experimental overview](index.md).

# Native skill registration investigation

Status: read-only discovery completed on an isolated Steam 1.0.1.2 fixture on
October 29, 2026. No skill identities, enum members, saves or production
installations were changed. This establishes reflected structure, not proof of
every compiled consumer. New native Skills/SkillPerks enrollment remains blocked.

## November 27 update: skills are keyed by their SkillData

Read from the current Game Pass mappings (5.6.1-261625) and a character save:

- **Records, XP and levels use the SkillData object.** These all refer to
  SkillData, not to the `ESkill` value: `SkillComponent.Skills`,
  `XPEvent.SkillXPList[].Skill`, `SkillXPGain.SkillData`, `XPBatches` and `GetSkillLevel`.
- **Gameplay references use the SkillData object too.** That covers recipes,
  equipment, items, perks, unlock rules, world requirements and notifications.
- **Saves store skills by PersistenceID**, as they store items:
  `GameProgress.Skills.Skills[] = {Id, Xp}`.
- **`ESkill` appears in only a few places.** These are `SkillData.SkillType`,
  the Skills menu order (`SkillOrderData.SkillOrder`), menu list rows
  (`SkillListItemData`) and `SkillSettings.SkillEquipmentUnlockConfig`.
- **SkillSubsystem adds no reflected fields** to the inherited registry
  containers. It has the same shape as the cooked native families RuneSchema
  already enrolls.

So the closed enum mainly affects menu placement. The compiled consumers of
`SkillType` were audited on November 29 (below).

<a id="eskill-audit"></a>

## November 29 update: ESkill audit of the shipping executable

Read from the Steam `RSDragonwilds-Win64-Shipping.exe` (228,354,280 bytes) with
the Iced disassembler over all 707,447 `.pdata` functions, and Ghidra 12.2
decompiles of every function found. The Game Pass executable cannot be read and
is assumed to be the same build; the live test covers it.

- `USkillData::GetSkillType` (RVA `0x17CA9F0`) is `movzx eax, byte [rcx+0B8h]`,
  matching the reflected offset. It has 17 compiled call sites in 13 functions.
- Every call site compares the value for equality with one game skill (Mining 9
  and Woodcutting 13 for gathering tools and resource damage, Cooking 5,
  Runecrafting 11, Artisan 2, Attack 3, Magic 8, Ranged 10), copies it (the
  Blueprint thunk; the Skills menu row `FSkillListItemData.SkillType`), or
  looks a skill's perk list up by it.
- The perk-list lookup (`0x6635B10`, from `0x6834AE4`) walks SkillPerkSubsystem's
  per-skill perk map (the map RuneSchema's perk index extends) and returns the
  **first** skill whose `SkillType` equals the value; it skips 0. Two skills that
  share a value therefore show each other's perks.
- No `switch` jump table, array indexed by the value, or check against 16/17
  (`ESkill_MAX`) exists among these calls or the 833 inlined byte reads at
  `+0xB8`. The `ESkill` UEnum is used only by its own registration; no compiled
  code converts or iterates it by reflection.
- Cooked Blueprints (all of `/Gameplay/`) compare `GetSkillType` only for held
  weapon types (Whetstone, Magic Focus, Enchant Weapon, Corruption Arrows, held
  melee/ranged spell requirements).

Result: a value above `ESkill_MAX` matches nothing it should not, and one unique
value per skill is required. RuneSchema now assigns them; see
[ESkill values](reference/loaders/skills.md#eskill-values).

**Skills loader.** Mods now add skills through the
[`skills` loader](reference/loaders/skills.md): cooked SkillData in the mod's own
PAK, enrolled at startup, with XP awarded from declared game functions. It
replaces the earlier `enableExperimentalSkillRegistry` test setting.
`NativeRegistries.Skills` still enrolls skills while the loader is enabled.
SkillPerks stay refused.

<a id="probe-results-november-27"></a>

## Probe results: records follow the registry

Probe 1 ran on Game Pass with RuneSchema 0.9.0.9 on UE4SS v4.0.0, at the main
menu, on a new character and on an existing character.

- **15 SkillData load, 12 are registered.** SkillSubsystem holds the 12 live
  skills, including Fishing (`/Fishing/`) and Agility (`/Agility/`) from the
  game's own add-on mounts. NetIds do not follow menu or name order.
- **Every character gets one record per registered skill.** A new character had
  12 records with 0 XP within 250 ms of spawning; an existing character had the
  same 12 with its saved XP. Both use the same order.
- **The Skills menu does not need `SkillOrderData`.** Its order list holds only
  base skills, yet Farming, Fishing and Agility appear in the menu.
- **`SkillArray_RemoveAfterCert` is not the source.** It lists 11 skills and
  leaves out Agility.
- **Defence, Herblore and Thieving are unregistered, not retired.** They live in
  `/Game/Gameplay/Character/Player/DeprecatedSkills/` with their own ESkill
  values (6, 7, 12), `MaxLevel` 50, `bSoftDeleted=false`, no
  `MigrationDataAsset`, no perks and a damage XP event each
  (`SkillDamage_Defence`, `SkillDamage_Herblore`, `SkillDamage_Thieving`). They
  get no records because they are not in SkillSubsystem.

<a id="restore-retired-skills"></a>

### Restoring the retired skills (completed test)

A temporary `restoreRetiredSkills` setting enrolled the game's own Defence,
Herblore and Thieving SkillData on Game Pass. Results:

- the registry went from 12 to 15 skills, with network IDs 13–15;
- every character, new and existing, had 15 records;
- the three skills appeared in the Skills panel with their icons, and counted
  toward total level;
- combat raised Attack but not Defence: nothing in the game awards XP to a
  retired skill.

The setting has been removed. These skills now come back as a mod: mod-owned
cooked copies with the original identities, declared through the
[`skills` loader](reference/loaders/skills.md) with their own XP sources. See
the RetiredSkills example in `docs/examples/RetiredSkills`.

## What the running game exposes

| Contract | Observed behavior or structure |
| --- | --- |
| SkillSubsystem | GameInstanceSubsystem; inherits the five Dominion data-registry containers. Exposes GetXPNeededForLevel and GetLevelFromXp. |
| SkillPerkSubsystem | Same inherited registry containers; no additional reflected fields observed on the native class. |
| SkillData | PersistenceID/InternalName plus SkillType, MaxLevel, MinorPerkConfigs, DamageXPEvent, modifier attributes, artwork and TrimmedCapeRecipe. |
| SkillPerkData | PerkModules, PerkUnlockInfo, FeatureTag and the normal identity/presentation fields. |
| SkillComponent | Skills array, SkillsToXPModifierAttributes, XPBatches, DefaultAttackSkill, native level/XP queries, AddXpFromEvent and OnRep_Skills. |
| Skill record | CurrentXP plus a SkillData object reference. |
| ESkill | Invalid=0; named values 1 through 16; ESkill_MAX=17. The list includes currently separate/native plugin skills such as Agility and Fishing. |

The probe found 15 loaded SkillData objects at the menu. That number is a
snapshot, not an enumeration contract or a list of every future skill.
Game-owned plugins already provide skills from mounts such as `/Agility/` and
`/Fishing/`; their full native integration is not evidence that extending the
enum at runtime recreates those consumers.

The UI uses a Blueprint-derived SkillComponent even at the character menu.
RuneSchema's existing character-preview/workbench code reads native SkillData
and XP thresholds. It does not construct new progression records. Existing save
edits also require an already-present saved skill ID and verified thresholds.

## Why adding to the registry is insufficient

Appending to PersistenceIDToDataMap, InternalNameToDataMap, AssetNameToDataMap,
NetIdToData and DataToNetIdMap would expose lookups. It would not establish:

- allocation/initialization of a new skill record on fresh and existing characters;
- how compiled ESkill switches, fixed arrays, MAX checks and attributes handle a
  new numeric value;
- the skill menu's ordering, visibility and perk-tree ownership;
- native XP event routing, batching, replication and level-up callbacks;
- perk startup caches, unlock requirements and feature-tag handling;
- missing-mod save behavior and identical client/server skill IDs.

Sharing another skill's SkillType shows that skill's perk list (see the
[ESkill audit](#eskill-audit)); XP and saves follow the SkillData. Adding a
reflected enum name does not rewrite compiled C++ consumers, which is why the
audit checked them. The enum loader keeps refusing `ESkill`; the skills loader
assigns the values.

## Smallest implementation worth testing

1. Cook a dedicated SkillData, perk fixture, XP event row, menu assets and
   gameplay consumers. Use stable owned identities; keep behavior in the PAK.
2. Capture native initialization for a game-owned plugin skill and reproduce its
   actual record/menu/attribute relationships. Verify the compiled enum boundary
   on both executables before assigning any additional ESkill value (Steam done
   November 29: [ESkill audit](#eskill-audit); Game Pass by live test).
3. Only then add a dedicated skill adapter at GameInstance startup. Stage all
   identities, reject duplicate SkillType/aliases, retain native IDs, and publish
   forward/reverse network mappings with the existing authority transaction.
4. Initialize progression through a verified native constructor/lifecycle path.
   Do not push an invented JSON or raw byte record into a replicated array.
5. Test a fresh character, an old copied character, XP events, level-up, perk
   unlock, save/reload, missing provider, late join and reconnection. Include
   Steam, Game Pass and a dedicated server.

If compiled consumers impose a closed enum, the alternative is a mod-owned
progression component/UI with cooked rules and stable mod persistence. That is
a different feature from a native skill registry and should be named as such.

Mod skills and perks that replace a game effect class (for example an armour
Class Bonus tier) must follow [Replacing game effect classes](EFFECT-CLASS-OVERRIDES.md),
or the game's tooltips read empty values from the replacement.

For now, use supported edits to existing native assets and tables, and existing
[player/world hooks](COOKED-NATIVE-DATA-FAMILIES.md) for cooked behavior. These
routes do not add a new skill or bypass the staged Skills/SkillPerks guard.

The capture used the documented UE4SS
[UStruct iteration](https://docs.ue4ss.com/dev/lua-api/classes/ustruct.html) and
[UEnum inspection](https://docs.ue4ss.com/dev/lua-api/classes/uenum.html) APIs.
