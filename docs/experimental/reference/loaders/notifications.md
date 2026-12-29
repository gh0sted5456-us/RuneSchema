---
channel: experimental
promote_to: reference/loaders/notifications.md
---

# Notifications loader (`FTUENotificationData` & `FixedTextNotificationData`)

The `notifications` loader creates or patches `FTUENotificationData` (tutorial popups, speech bubbles, and Bink video hints) and `FixedTextNotificationData` (`TagToTextMap` HUD messages) from `mods/<Mod>/notifications/*.json(c)`.

## File location & lifecycle

```text
RuneSchema/mods/<ModName>/notifications/10-notifications.jsonc
```

- **Phase:** `GameInstanceInit` (enrolls into `FTUENotificationDataSubsystem` and `FixedTextNotificationDataSubsystem` with deterministic NetIds).
- **Schema (on promotion to main):** `https://gh0sted5456-us.github.io/RuneSchema/schemas/notifications.schema.json`
- **Experimental schema download:** [notifications.schema.json](../../schemas/notifications.schema.json)
- **Cooked PAK lanes:** `NativeRegistries.FTUENotifications`, `NativeRegistries.FixedTextNotifications`
- **Config toggles:** `[loaders] notifications = true`, `[loaderLogging] notifications = false`

## Example

```jsonc
{
  "$schema": "https://gh0sted5456-us.github.io/RuneSchema/schemas/notifications.schema.json",
  "NewFTUE": {
    "WelcomeHint": {
      "Type": "Basic",
      "Title": "Custom Content Active",
      "Text": "Visit the workbench to craft new recipes from this mod.",
      "ShowForLonger": true
    }
  },
  "NewFixedText": {
    "ModMessages": {
      "TagToText": {
        "Notification.MyMod.Locked": "You need a higher skill level to use this."
      }
    }
  }
}
```
