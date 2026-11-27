# Skill registry probes

Use these only on an isolated test copy of the game, with a throwaway character
and a backed-up save folder. They are for the skill registry work in
[Native skill registration](../../docs/experimental/SKILL-REGISTRY.md).

## Probe 1: how the game fills a character's skill list (read-only)

`RuneSchemaSkillProbe` is a UE4SS Lua mod. It reads objects and writes nothing.
It logs, with the prefix `[SkillProbe]`:

- every SkillData: path, PersistenceID, InternalName, `SkillType`, `MaxLevel`;
- the SkillSubsystem and SkillPerkSubsystem registry sizes, and the SkillData behind each network ID;
- each `SkillOrderData` (the Skills menu order, a list of `ESkill` values);
- every SkillComponent: when it is built, 0.25, 2 and 8 seconds later, on
  `OnRep_Skills`, and every 10 seconds when it changes. Each line has the
  record order, XP, SkillData and `SkillArray_RemoveAfterCert`.

### Run it

1. Copy `RuneSchemaSkillProbe` into the test copy's `ue4ss/Mods` folder and add
   `RuneSchemaSkillProbe : 1` to that copy's `mods.txt`. Don't do this on a real install.
2. Start the game. At the main menu, wait 10 seconds.
3. Create a new character and enter a world. Wait 30 seconds, then quit.
4. Load an existing test character and enter a world. Wait 30 seconds, then quit.
5. Send `UE4SS.log` back. Only the `[SkillProbe]` lines are needed.

### What the log answers

- Whether the Skills array is filled from the subsystem registry, from
  `SkillArray_RemoveAfterCert`, or from the save, and when.
- Whether the record order follows `SkillOrderData` or the network IDs.
- Whether a skill with no `SkillOrderData` entry still gets a record.

## Probe 2: one test skill end to end

Run this only after probe 1's log has been read.

1. In the test copy's RuneSchema `settings.ini`, set
   `enableExperimentalSkillRegistry = true`.
2. Cook a test mod with one SkillData:
   - a new PersistenceID and InternalName;
   - `SkillType` = Invalid;
   - an icon;
   - `MaxLevel` 99.

   List it in the mod's registry manifest under `NativeRegistries.Skills`.
3. Start the game. The log should show
   `[NATIVE-REGISTRY][ENROLLED] … lane='Skills'` and
   `[SKILL-REGISTRY][EXPERIMENTAL]`, and probe 1 should list the skill in the
   subsystem.
4. On a new and on an existing character, check:
   - the skill has a record;
   - an XP event row for it awards XP;
   - its level reads back;
   - the save writes its `Id`, and reloading restores it.

The setting only enrolls the SkillData. If probe 1 shows the game does not make
records for registered skills by itself, record creation is the next piece of code.
