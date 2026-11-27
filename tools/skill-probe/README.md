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

## Probe 2: find the function for an XP source

A few seconds after the main menu, the probe lists every game function named
for blocking, parrying, guarding, deflecting or XP, and every function of a
Blueprint class named that way (`[SkillProbe] Watching ...`). It hooks them
read-only and logs the first 20 calls of each (`[SkillProbe] Called ...`).

1. Enter a world and do the action, for example block a few hits.
2. Find the `Called` lines from that moment.
3. Use that function as an XP source's `Function` in the mod's skills file.

## Adding a skill

Mods add skills through the `skills` loader: see
`docs/experimental/reference/loaders/skills.md` and the RetiredSkills example
in `docs/examples/RetiredSkills`. Probe 1 confirmed that every character gets a
record for each registered skill, so the loader only enrolls the skill and
awards XP from its sources.
