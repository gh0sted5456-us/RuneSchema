---
channel: experimental
promote_to: reference/loaders/emotes.md
---

# Emotes loader (`EmoteData`)

The `emotes` loader creates or patches `EmoteData` assets (player emote display names, icons, and animation montages) from `mods/<Mod>/emotes/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/emotes/10-emotes.jsonc
```

- **Phase:** `GameInstanceInit` (constructs rooted `/Game/RuneSchema/<Mod>/Emotes/EMOTE_<Id>.EMOTE_<Id>` assets).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/emotes.schema.json`
- **Experimental schema download:** [emotes.schema.json](../../schemas/emotes.schema.json)
- **Cooked PAK lane:** `NativeRegistries.Emotes`
- **Config toggles:** `[loaders] emotes = true`, `[loaderLogging] emotes = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/emotes.schema.json",
  "NewEmotes": {
    "KnightSalute": {
      "DisplayName": "Knight's Salute",
      "Icon": "/MyMod/UI/T_Emote_Salute.T_Emote_Salute",
      "Montage": "/MyMod/Anims/AM_Emote_Salute.AM_Emote_Salute"
    }
  }
}
```
