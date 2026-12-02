# Bink videos & movies (Skills, Quests, Events)

RuneSchema supports native Dragonwilds **`UBinkMediaPlayer`** playback across **Skills** (perk usage previews), **Quests** (quest & objective clips), and **Events** (encounter/boss triggers).

Every `Video` field accepts **either** form:

1. **Zero-cooking mod-local `.bk2` file** — e.g. `"videos/spell_demo.bk2"` inside `RuneSchema/mods/<ModName>/`. RuneSchema constructs and caches a runtime `UBinkMediaPlayer` pointed at that file automatically. No Unreal Editor cooking or `.pak` is required.
2. **Cooked `UBinkMediaPlayer` asset path** — e.g. `"/MyMod/Videos/BM_Spell.BM_Spell"` (from a mod `.pak`) or any vanilla asset under `"/Game/..."`.

## Format & conversion (`.mp4` / `.gif` → `.bk2`)

Dragonwilds' native video widgets (`UDomVideoPlayer`, `UFTUENotificationData`, `UNotificationVideoTutorialData`, `USkillPerkData::PerkUsageVideo`) only play **Bink 2 (`.bk2`)** via UE's Bink Media Player plugin.

To convert an `.mp4`, `.mov`, `.webm`, or animated `.gif`:

1. Download **RAD Video Tools** (free Bink 2 encoder from RAD Game Tools / Epic).
2. Select your source `.mp4` or `.gif` and click **Bink it!**.
   - For silent perk loops / GIF conversions, disable audio in the encoder and set `"Sound": "None"` (the default for skill perks).
   - For narrated quest/event clips, keep audio and set `"Sound": "Simple"` (the default for quests and events).
3. Save the resulting `.bk2` file inside your mod folder, e.g. `RuneSchema/mods/<ModName>/videos/my_clip.bk2`.

### Optional subtitles (`.srt`)

Bink automatically loads subtitle files placed next to a `.bk2` using the matching base filename and UE language suffix:

```text
RuneSchema/mods/MyMod/videos/intro.bk2
RuneSchema/mods/MyMod/videos/intro_en.srt
```

## Windows loose-file rule (important for cooked assets)

On Windows, Unreal's Bink plugin opens videos through the OS filesystem (`BinkPluginOpenUTF16`), **not** through UE's `.pak` virtual filesystem. A `.bk2` file packed inside a `.pak` cannot be streamed by Bink on Windows.

- **Recommended (easiest)**: Put `.bk2` files directly in your mod folder (`RuneSchema/mods/<ModName>/videos/*.bk2`) and reference them by relative path (`"videos/my_clip.bk2"`). No `.pak` or UE cooking needed, and it works cleanly across Steam and Game Pass installs.
- **Cooked `UBinkMediaPlayer` assets**: If you cook a `UBinkMediaPlayer` `.uasset` inside a mod `.pak`, keep its `.bk2` file loose under `RSDragonwilds/Content/Movies/` (matching the relative URL stored on the `UBinkMediaPlayer` asset), or reference a vanilla cooked `/Game/...` `UBinkMediaPlayer`.

## Schema summary

A `Video` entry can be either a **path string** (using the loader's defaults) or an **object**:

```jsonc
{
  "Path": "videos/boss_intro.bk2",   // Cooked /Mount/Path/Asset.Asset OR mod-relative .bk2
  "Text": "Watch for the slam.",     // Optional caption (quests/events, max 512 chars)
  "On": "BossStarted",               // Trigger (quests/events only; disallowed on skills)
  "Looping": false,                  // Default: true on skills, false on quests/events
  "Sound": "Simple"                  // "None" or "Simple" (default: "None" on skills, "Simple" on quests/events)
}
```

### Supported triggers by loader

| Loader | Location | Field(s) | `On` values | Default `On` |
| --- | --- | --- | --- | --- |
| **Skills** | `NewSkills.<Name>.Perks[]` & `Perks.<Path>` | `Video` | *(none — sets `PerkUsageVideo`)* | — |
| **Quests** | Quest root | `Video` or `Videos` (1–8) | `Accept`, `Complete`, `Both` | `Accept` |
| **Quests** | Objective (`Collect`, `Kill`, `Acquire`) | `Video` | `Active`, `Complete`, `Both` | `Active` |
| **Events** | Event root | `Video` or `Videos` (1–8) | `Started`, `WaveStarted`, `BossStarted`, `Completed`, `Failed` | `Started` |

Adding or editing quest videos is presentation-only and does **not** reset saved player quest progress.
