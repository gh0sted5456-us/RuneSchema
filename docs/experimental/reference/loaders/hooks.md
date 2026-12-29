---
channel: experimental
promote_to: reference/loaders/hooks.md
---

# Hooks loader (`PlayerHook` & `WorldHook`)

The `hooks` loader creates or patches `PlayerHook` (including native subclasses `AddItemsAndSkillsPlayerHook`, `TextNotificationsPlayerHook`, `TextNotificationsAndJournalPlayerHook`, `FTUENotificationPlayerHook`, and `NarrativeIntroPlayerHook`) and `WorldHook` progression triggers from `mods/<Mod>/hooks/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/hooks/10-hooks.jsonc
```

- **Phase:** `GameInstanceInit` (enrolls into `PlayerHooksSubsystem` and `WorldHooksSubsystem` with deterministic NetIds).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/hooks.schema.json`
- **Experimental schema download:** [hooks.schema.json](../../schemas/hooks.schema.json)
- **Cooked PAK lanes:** `NativeRegistries.PlayerHooks`, `NativeRegistries.WorldHooks`
- **Config toggles:** `[loaders] hooks = true`, `[loaderLogging] hooks = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/hooks.schema.json",
  "NewPlayerHooks": {
    "StarterGreeting": {
      "HookType": "TextNotifications",
      "CanBeTriggeredMultipleTimes": false,
      "Notifications": [
        { "Tag": "Notification.MyMod.Welcome", "Text": "Welcome to the expanded realm!" }
      ]
    }
  },
  "NewWorldHooks": {
    "VaultOpened": {
      "CanBeTriggeredMultipleTimes": false
    }
  }
}
```
