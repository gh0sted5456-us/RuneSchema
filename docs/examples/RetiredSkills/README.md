# RetiredSkills example

Brings back Defence, Herblore and Thieving as mod-owned skills through the
[skills loader](../../experimental/reference/loaders/skills.md).

```text
RuneSchema/mods/RetiredSkills/
  skills/10-retired-skills.jsonc
  paks/RetiredSkills/RetiredSkills.pak (+ .utoc/.ucas)
```

The PAK mounts at `/RetiredSkills/` and contains three cooked `SkillData` assets:

| Asset | PersistenceID | InternalName | SkillType |
| --- | --- | --- | --- |
| `/RetiredSkills/Skills/SKILL_Defence.SKILL_Defence` | `JOeGVO8aVUaGeZK7DwsDMA` | `skill_defence` | 6 (Defence) |
| `/RetiredSkills/Skills/SKILL_Herblore.SKILL_Herblore` | `Z_h4bom-ME2cScgMMCAJRA` | `skill_herblore` | 7 (Herblore) |
| `/RetiredSkills/Skills/SKILL_Thieving.SKILL_Thieving` | `bEYEBHGxEEyt4E_CgLoAVQ` | `skill_thieving` | 12 (Thieving) |

These reuse the identities of the game's retired assets in
`/Game/Gameplay/Character/Player/DeprecatedSkills/`, which the game loads but
never registers. The icons can stay soft references to the game's textures.
Set `MaxLevel` in the cook or in the skills file.

Each skill gets XP only from the XP sources in the skills file. Use the skill
probe to find the function that fires for the action (for Defence, a
successful block), then add it under `XPSources`.
