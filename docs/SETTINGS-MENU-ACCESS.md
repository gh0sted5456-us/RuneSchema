# Settings Menu PIN and saved Helpy access

With the host integration enabled, a successful server PIN unlock grants RuneSchema/Helpy
authorization to the connected character. There is no second Helpy PIN prompt.
RuneSchema saves that character in its existing authorized-player list in the
server's `settings/settings.ini`, so authorization survives a server restart.
Settings Menu's server PIN remains its own credential; this link does not copy
the PIN into RuneSchema.

An active [Honest Playthrough policy](#honest-playthrough-in-helpy) can still restrict actions. An authorized character can use
the existing server-backed Helpy tools and manage RuneSchema player authorization.
Native game ownership and native game Admin changes keep their separate owner
checks. Item identities, quantities, delivery flags and transfer receipts still
undergo their existing checks.

## Setup and revocation

Use both updated DLLs. RuneSchema now ships `sm.json` instead of `modmenu.json`.
Its **Settings → Server access → Settings Menu PIN grants full Helpy access**
setting defaults to **On** on the host. Personal controls still edit the player's
own RuneSchema settings. Changing the host switch takes effect through the
existing watched settings and policy-push path; this adds no polling.

Enter the server's existing PIN through Settings Menu's **Unlock with PIN**.
Settings Menu verifies the signed request, then supplies the server's native
owning player controller to RuneSchema. RuneSchema identifies the character from
that controller, never from a client-supplied GUID, account name or display name.
The character must be initialized in an authoritative game world.

Helpy's connected-player controls can revoke saved RuneSchema authorization.
Turning the link off stops future linked approvals; it does not erase existing
approvals. Someone who still knows a valid PIN can authorize themselves again
while the link is enabled. Rotating the PIN does not revoke saved characters.

Helpy's existing successful PIN authentication also saves full authorization
instead of granting only a temporary session. Its separate opt-in and PIN
validation remain required for that entry point.

## Compatibility and failure handling

Settings Menu finds RuneSchema's optional native export only in the loaded
`Mods/RuneSchema/dlls/main.dll`. It does not load another copy. Older or absent
RuneSchema versions leave Settings Menu's own unlock working. If RuneSchema
cannot save the approval, Settings Menu reports that Helpy authorization was not
saved; it does not claim the link succeeded.

RuneSchema's `sm.json` uses the `ini-json` settings format: INI sections with JSON
boolean, string and number literals. The updated Settings Menu preserves those
types and unrelated private fields. The whole RuneSchema settings file is never
mirrored to clients. Existing RuneSchema settings are retained; the template
does not replace a player's settings file.

## Honest Playthrough in Helpy

This feature requires a RuneSchema build newer than the 1.0.4 download and a
Settings Menu provider with the V1 Helpy exports. Existing server access and
[delivery flags](HELPY-DELIVERY-FLAGS.md) still apply.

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

### Multiplayer and recovery

The host checks the requesting player again when a queued operation runs.
Travel also checks permission after terrain preparation. A local unlock alone
does not grant remote access. The server must recognize the requesting player's
unlock or admin exception. A pending Vault transfer accounts for confirmed
changes before stopping further requests.

A standalone Helpy session with no game attached has no active world policy.
These controls apply to Helpy. They do not prevent external save edits,
govern other mods' rewards, or block normal gameplay and movement recovery.
Missing or older Settings Menu installations keep their existing behavior.
