---
channel: experimental
promote_to: SETTINGS-MENU-ACCESS.md
---

# Honest Playthrough in Helpy

**Experimental.** Requires a Settings Menu provider with the V1 Helpy exports.
Existing [server access](../SETTINGS-MENU-ACCESS.md) and
[delivery flags](../HELPY-DELIVERY-FLAGS.md) still apply.

Open **Settings Menu → World → Lockdown & Admin** to manage Helpy restrictions
and unlock or re-lock the session. PIN entry stays in Settings Menu.
The policy lets you restrict individual actions while still browsing the map,
inventory and item catalogue.

| Setting | Effect while locked |
| --- | --- |
| Vault | Blocks deposits, withdrawals, imports and adding items to the Vault. |
| Item delivery | Blocks direct grants, cart deliveries, item additions and larger stacks in the save editor. Vault withdrawals and creating new Vault items also need delivery permission. |
| Teleport | Blocks map, coordinate, island and party travel through Helpy. |
| Cheats | Blocks Helpy actor and building spawns, building imports, skill edits and gear changes. |
| Auto-launch | Prevents the game from starting Helpy automatically when the local provider reports the lock at startup. |
| Hotkey | Prevents opening Helpy with the keyboard or controller shortcut. It still lets you close the window. |

The last two settings need a provider that implements the additional startup
and shortcut bits. A server policy received on join cannot undo an earlier
desktop launch. Neither option changes manual desktop startup.

## Multiplayer and recovery

The host checks the requesting player again when a queued operation runs.
Travel also checks permission after terrain preparation. A local unlock alone
does not grant remote access. The server must recognize the requesting player's
unlock or admin exception. A pending Vault transfer accounts for confirmed
changes before stopping further requests.

A standalone Helpy session with no game attached has no active world policy.
These controls apply to Helpy. They do not prevent external save edits,
govern other mods' rewards, or block normal gameplay and movement recovery.
Missing or older Settings Menu installations keep their existing behavior.

<!-- Historical section anchors retained during 1.0 promotion. -->
<span id="compatibility-and-failure-handling"></span>
<span id="settings-menu-pin-and-saved-helpy-access"></span>
<span id="setup-and-revocation"></span>
