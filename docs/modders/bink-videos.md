# Recording & Associating Videos (Skills, Spells, Quests, Events)

This guide walks through recording gameplay clips, converting them into Dragonwilds' native **Bink 2 (`.bk2`)** format, and associating them with **Skill Perks**, **Utility Spell Unlocks**, **Quests & Objectives**, and **Events / Boss Encounters** — without needing Unreal Editor or a `.pak` file.

RuneSchema supports **both** ways of supplying a video on every `Video` field:

1. **Mod-local `.bk2` file (recommended, zero cooking)** — Drop `.bk2` files into `RuneSchema/mods/<ModName>/videos/` and reference them by relative path (for example `"videos/spell_demo.bk2"`). RuneSchema creates and caches a runtime `UBinkMediaPlayer` automatically.
2. **Cooked `UBinkMediaPlayer` asset path** — Reference a cooked `/Script/BinkMediaPlayer.BinkMediaPlayer` asset (for example `"/MyMod/Videos/BM_Spell.BM_Spell"` or any vanilla `"/Game/..."` asset).

---

## Step 1: Record your clip

Record short, focused gameplay footage using **OBS Studio**, **NVIDIA ShadowPlay**, **AMD ReLive**, **Xbox Game Bar**, or **ShareX**:

| Use case | Recommended length | Resolution & FPS | Audio |
| --- | --- | --- | --- |
| **Skill perk preview** (`PerkUsageVideo`) | 3–8 seconds (loops cleanly) | `1280×720` (16:9), `30 fps` | Silent (`"Sound": "None"`) |
| **Quest / objective clip** | 5–15 seconds | `1280×720` or `1920×1080` (16:9), `30 fps` | Optional (`"Sound": "Simple"` or `"None"`) |
| **Event / boss intro movie** | 5–20 seconds | `1280×720` or `1920×1080` (16:9), `30 fps` | Recommended (`"Sound": "Simple"`) |

Tips for clean results:
- Export or trim your recording to `.mp4` (H.264) or `.gif` first.
- Keep filenames simple (letters, digits, `_`, `-`), e.g. `perk_firebolt.mp4` or `boss_warlord_intro.mp4`.
- Toggle HUD off while recording perk/boss previews so the clip looks native inside the game's Skills panel and video notification card.

---

## Step 2: Convert `.mp4` / `.gif` → `.bk2` (Bink 2)

Dragonwilds' native video widgets (`USkillPerkData::PerkUsageVideo`, `UNotificationsSubsystem::DispatchVideoTutorialNotification`, `UDomVideoPlayer`) only play **Bink 2 (`.bk2`)** via UE's Bink Media Player plugin.

1. Download and install **RAD Video Tools** (free Bink 2 encoder from RAD Game Tools / Epic).
2. Open **RAD Video Tools** and browse to your `.mp4` or `.gif`.
3. Select the file and click **Bink it!**.
4. Configure output settings:
   - **Output file**: Name it `<clip_name>.bk2` (make sure the extension is `.bk2`, Bink 2 — not legacy `.bik`).
   - **Silent perk loops / GIFs**: Set audio compression to **Don't compress audio** / disabled, and keep `"Sound": "None"` in JSON.
   - **Narrated quest/event clips**: Leave audio enabled and use `"Sound": "Simple"` in JSON.
   - **Quality / data rate**: Default Bink 2 settings work well; `1280×720` at ~2–4 Mbps keeps mod downloads small and crisp.
5. Click **Bink** to encode.

---

## Step 3: Place files in your mod folder

Put your `.bk2` files inside your mod directory (any subfolder works; `videos/` is the convention):

```text
RuneSchema/mods/MyMod/
├── videos/
│   ├── perk_spark.bk2
│   ├── quest_forge_intro.bk2
│   ├── quest_forge_intro_en.srt    # Optional subtitles (auto-loaded by Bink)
│   └── boss_warlord.bk2
├── skills/
│   └── 10-skills.jsonc
├── quests/
│   └── 10-quests.jsonc
└── events/
    └── 10-events.jsonc
```

### Optional subtitles (`.srt`)

Bink automatically loads `.srt` subtitle files placed next to a `.bk2` when named `<base>_<lang>.srt` (for example `quest_forge_intro_en.srt` beside `quest_forge_intro.bk2`). No extra JSON field is needed.

---

## Step 4: Associate videos in JSON

Every `Video` field accepts either a **string shorthand** (uses loader defaults) or a **full object**:

```jsonc
{
  "Path": "videos/boss_warlord.bk2",  // Mod-relative .bk2 OR cooked /Mount/Path/Asset.Asset
  "Text": "Watch for the ground slam.", // Optional caption on quest/event video cards (max 512 chars)
  "On": "BossStarted",                // Trigger (quests & events only; omitted on skills)
  "Looping": false,                   // Default: true on skills, false on quests/events
  "Sound": "Simple"                   // "None" or "Simple" (default: "None" on skills, "Simple" on quests/events)
}
```

### A. Skill Perks (`USkillPerkData::PerkUsageVideo`)

Defaults: `Looping: true`, `Sound: "None"`. (`On` is not used on skills.)

Works on both JSON-only **`NewSkills.<Name>.Perks[]`** and cooked **`Perks.<Path>`**:

```jsonc title="RuneSchema/mods/MyMod/skills/10-skills.jsonc"
{
  "NewSkills": {
    "Arcana": {
      "Name": "Arcana",
      "Perks": [
        {
          "Id": "Spark",
          "Level": 1,
          "Name": "Spark",
          "Description": "Channel a quick arc of lightning.",
          "Video": "videos/perk_spark.bk2"
        },
        {
          "Id": "Tempest",
          "Level": 15,
          "Name": "Tempest",
          "Video": {
            "Path": "videos/perk_tempest.bk2",
            "Looping": true,
            "Sound": "Simple"
          }
        }
      ]
    }
  },
  "Perks": {
    "/MyMod/Perks/PERK_CookedSpell.PERK_CookedSpell": {
      "Video": "videos/perk_cooked_spell.bk2"
    }
  }
}
```

### B. Quests & Objectives

Defaults: `Looping: false`, `Sound: "Simple"`.

- **Quest root**: Use either `Video` (single) or `Videos` (array of 1–8, exclusive with `Video`).
  - Supported `On` values: `"Accept"` (default), `"Complete"`, `"Both"`.
- **Objective** (`Collect`, `Kill`, `Acquire` — both single-objective and staged quests): Use `Video`.
  - Supported `On` values: `"Active"` (default), `"Complete"`, `"Both"`.

```jsonc title="RuneSchema/mods/MyMod/quests/10-quests.jsonc"
{
  "Id": "ancient_forge",
  "PersistenceID": "AAAAAAAAAAAAAAAAAAAAAA",
  "Title": "Rekindle the Forge",
  "Description": "Gather timber and light the ancient forge.",
  "Videos": [
    {
      "Path": "videos/quest_forge_intro.bk2",
      "On": "Accept",
      "Text": "Follow the ridge road to find the dormant forge."
    },
    {
      "Path": "videos/quest_forge_complete.bk2",
      "On": "Complete",
      "Text": "The ancient forge burns once again!"
    }
  ],
  "Stages": [
    {
      "Id": "gather",
      "Objectives": [
        {
          "Id": "logs",
          "Type": "Collect",
          "Text": "Collect 5 logs.",
          "Item": "/Game/Gameplay/Items/ITEM_Log.ITEM_Log",
          "Count": 5,
          "Video": {
            "Path": "videos/objective_logs_done.bk2",
            "On": "Complete",
            "Text": "Return to the forge with the timber."
          }
        }
      ]
    }
  ],
  "Reward": {
    "Item": "/Game/Gameplay/Items/ITEM_Reward.ITEM_Reward",
    "Count": 1
  }
}
```

Adding or editing quest videos is **presentation-only** and will **not** reset saved player quest progress.

### C. Events & Boss Movies

Defaults: `Looping: false`, `Sound: "Simple"`.

- Use either `Video` (single) or `Videos` (array of 1–8, exclusive with `Video`).
- Supported `On` values: `"Started"` (default), `"WaveStarted"`, `"BossStarted"`, `"Completed"`, `"Failed"`.

```jsonc title="RuneSchema/mods/MyMod/events/10-events.jsonc"
[
  {
    "Id": "warlord_raid",
    "TimeoutSeconds": 600,
    "Videos": [
      {
        "Path": "videos/raid_start.bk2",
        "On": "Started",
        "Text": "Defend the outpost from the incoming raid!"
      },
      {
        "Path": "videos/boss_warlord.bk2",
        "On": "BossStarted",
        "Text": "The Warlord enters the arena — watch for the slam!"
      },
      {
        "Path": "videos/raid_victory.bk2",
        "On": "Completed",
        "Text": "The raid has been broken."
      }
    ],
    "Waves": [
      [{ "SpawnID": "raider_grunt", "Location": [1000, 2000, "$"] }],
      [{ "SpawnID": "raider_warlord", "Location": [1000, 2000, "$"] }]
    ]
  }
]
```

---

## Step 5: Using cooked `UBinkMediaPlayer` assets (optional)

You can also reference a cooked `UBinkMediaPlayer` asset path anywhere a `Video` is accepted:

```jsonc
"Video": "/MyMod/Videos/BM_Spell.BM_Spell"
```

### Important Windows loose-file rule

On Windows, Unreal's Bink plugin opens videos via the OS filesystem (`BinkPluginOpenUTF16`), **not** through UE's `.pak` virtual filesystem. A `.bk2` packed inside a `.pak` cannot be streamed by Bink on Windows.

- **Easiest (zero-cooking)**: Keep `.bk2` files loose inside `RuneSchema/mods/<ModName>/videos/*.bk2` and reference them by relative path (`"videos/clip.bk2"`). This works identically on Steam and Game Pass with no `.pak` required.
- **Cooked `UBinkMediaPlayer` assets**: If you cook a `UBinkMediaPlayer` `.uasset` inside a `.pak`, ship its `.bk2` file loose under `RSDragonwilds/Content/Movies/` matching the relative URL stored on the `UBinkMediaPlayer` asset, or point at an existing vanilla `/Game/...` `UBinkMediaPlayer`.

---

## Step 6: Testing & troubleshooting

1. Restart the game (or reload your mod) and open `ue4ss/UE4SS.log`.
2. Trigger your skill perk preview, quest accept/complete, or event milestone.
3. Check for `[VIDEO]` log entries if a clip doesn't appear:
   - **File not found**: Verify the relative path matches `RuneSchema/mods/<ModName>/<Path>` and ends in `.bk2` (`.mp4` and `.gif` are rejected at parse time).
   - **Path rejected**: Relative paths cannot start with `/`, contain `:`, or use `..` traversal. Cooked paths must use full `/Mount/Path/Asset.Asset` form.
   - **Both `Video` and `Videos` set**: Use either `Video` (one clip) or `Videos` (1–8 clips), not both on the same quest or event.
   - **No audio or unwanted audio**: Toggle `"Sound": "Simple"` vs `"Sound": "None"` (and confirm whether audio was included when encoding in RAD Video Tools).
   - **Video plays once instead of looping**: Set `"Looping": true` (default for skills is `true`; default for quests/events is `false`).

---

## Utility Spell Unlock Previews (`spells` Loader)

When defining a `NewSpell` with an `Unlock` block in `mods/<ModName>/spells/*.json(c)`, add `Unlock.Video` to attach a looping `.bk2` preview directly to the auto-generated perk's `PerkUsageVideo`:

```jsonc
{
  "NewSpells": {
    "SwiftWindstep": {
      "Name": "Swift Windstep",
      "Unlock": {
        "Skill": "/Game/Gameplay/Character/Player/Skills/SKILL_Magic.SKILL_Magic",
        "Level": 5,
        "Video": "videos/swift_windstep.bk2"
      }
    }
  }
}
```
