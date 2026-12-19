# Helpy desktop app

For screenshots and troubleshooting, open the [Helpy support guide](HELPY-SUPPORT.md).

Helpy runs as `Helpy.exe` from
`RuneSchema/Helpy/`, beside its bridge and `SDL3.dll`.
On clients, AppData holds settings, caches, profiles and logs. Dedicated installations use [server-local storage](servers/dedicated-setup.md#dedicated-server-profile-paths). Keep all components from one
matching runtime package.

## Welcome splash and map

In **Settings → Backgrounds → Welcome splash**, choose which logos rotate,
set seconds per logo, or turn off the artwork crossfade. The RuneSchema logo
uses your theme accent. Backgrounds crossfade when optional artwork is
available. Windows reduced motion holds a static splash.

The footer follows the active input mode. Item Bay shows mouse buttons,
keyboard shortcuts, or controller glyphs. Drag one card or a selected group
onto the cart or the **Drop into cart** target above the results.

In **World → Map**, click a world map zone for its close-up, or choose a zone from the picker. The map opens without boundary lines or ocean tint. Turn on **Transport outlines** to see region boundaries. **Filters → Portal and region landmarks** controls pins separately. Landing cautions appear beside the coordinates. **Scorned Wilderness** uses a separate coordinate view. **Find player** opens the player's area, and **Fit map** resets the current view.


## Search and refresh Item Bay icons

Search by display name, internal name or asset path. Try `ash logs`, `ash log`,
`logs ash` or `ashlogs`. Helpy recognizes the log names for Ash, Oak, Maple,
Willow, Evergreen, Magic and Yew even before the game supplies their display
names. Your category and source filters still apply.

Search uses cached items first and can also look up items in the running game. Type `source:` and a mod name, such as `source:JBM helmet`, to search one source; see [Search by source](experimental/CHARACTER-SHEET.md#search-by-source). Verified live discoveries are saved for later searches. Right-click an item to recapture its icon or refresh the item icons for its mod. Mod-wide refresh requires **Keep icons between launches**.

## Cache updates and notifications

| Action | Where |
| --- | --- |
| Build caches for enabled mods sequentially | **Home → Build enabled mod caches**, or **Mods → Cache enabled mods** |
| Pause, resume or stop a build | The Tools progress view |
| Review cache changes and job results | **Notifications**, below Report a bug |
| Resync vanilla files after a game update | The **i Game cache update** action on Items |
| Rebuild every cache: game files, then each enabled mod, with pictures | **Home → Full resync**, or **Full resync** in the game cache update dialog |
| Switch display/internal item names immediately | Item Bay's settings cog |

The read-only PAK builder works with the assigned game open or closed. Existing
cached items and pictures remain available while it builds; completed results
are imported into platform AppData. Disabled or removed sources are excluded.
ID.txt versions and local tracking fingerprints can prompt cache updates.

**Settings → Cache** decides which source Helpy shows first. With **Cache first**,
saved items appear at once and the running game checks them in the background;
live results replace them in place. With **Game first**, Helpy shows the
game's live pages and uses the cache only when a live page is unavailable.
Gameplay actions are always checked against the running game. After a full
resync, the item list reloads from the new caches.

Cached searches run separately from the interface. New live results are learned
for later searches. A readable name replaces an internal key; unresolved metadata
does not downgrade it. A cache without display text needs corrected metadata.

Use checks, **Ctrl+click**, or **Select multiple** with a controller, then
**Send to cart**. Adding items clears that selection. Drag/drop and right-click
remain available. Different asset paths may legitimately share a display name.

## Mods and UE4SS inventory

Mods, Settings, Tools and Server Settings use category/content panes with
independent scrolling. In Mods, choose **RuneSchema mods**, **Server comparison**
or **UE4SS mods**. Apply staged order changes for the next launch.

UE4SS entries use cards; **Compact** switches to a table. **Manage external UE4SS
mods** opts into editing `mods.txt` and backed-up `enabled.txt` overrides.
**RuneSchema loaders** changes only a mod's nested `ue4ss/status.txt`: `0` disables
that loader, `1` or no file enables it. The parent's PAK/JSON content is separate.
These actions do not unload running scripts.

Versions come from optional ID.txt, mod.json or Mod Menu metadata. Missing
versions are labelled **Unversioned** and excluded from host-alignment totals.
Configured state and observed loader health are separate. See
[metadata and controls](MOD-METADATA-AND-CONTROLS.md).

### Selected mod licenses (in development)

Select a RuneSchema or UE4SS mod card to give it a gold border. Open **License**
at the bottom of the internal navigation to read its bundled notices. Compact
UE4SS rows can also be selected. Selection does not enable a mod or change its order.

Helpy reads common `LICENSE`/`LICENCE`, `COPYING`, `NOTICE`, terms and conditions
files, including `conditions.license` and `license-jonesing4space.txt`. It also
checks the mod's immediate `licenses`, `licences` and `legal` folders. Each notice
is shown separately and can be copied; **Refresh license** reloads local changes.
Files load in the background, without a connected game or a network request.

**Open mod page** uses the author link from `ID.txt` or supported metadata. If a
local notice is missing, check the permissions or license on that page. Helpy
does not scrape Nexus Mods/CurseForge or infer a license from a download link.


## Startup and the system tray

1. Install the complete package and launch Dragonwilds. Helpy normally starts
   in the tray; use **Open window at startup** to show it immediately.
2. Press **F2** while the assigned game has focus, or open the RuneSchema tray icon.
3. Use **Home → Quick settings** or **Settings → Helpy** to change preferences.

Display, Startup, Cache, Performance and Saves tabs share the same controls in
both locations. Changes apply immediately unless marked for the next launch.
The top-left RuneSchema logo returns to the splash page. The navigation bar can
collapse or remain pinned.

**Close to system tray** makes X/Alt+F4 hide the window. Use **Exit Helpy** to quit.
The tray tooltip identifies the runtime. Windows controls whether its icon is
visible or under the overflow arrow. If the tray is unavailable, Helpy uses the
taskbar instead.

**Exit game-launched Helpy when the game closes** follows the game or server
process that started Helpy. Helpy opened from its desktop shortcut stays
available after the game closes. A temporary bridge disconnect keeps either
session open.

The executable stays in its installed runtime folder. The desktop shortcut
points there and identifies the installation. Game auto-launch uses Explorer's
desktop environment instead of inheriting a Steam/Xbox session. AppData is not
an executable installation directory.

## Use it with the game closed

Open the runtime's `Helpy.exe` or its desktop shortcut. Saved names, pictures,
filters and carts work offline. Settings, next-launch mod order, imports and
cache tools remain available. Use **Mods → Refresh** after changing files elsewhere.

Missing-folder rows can be removed from the load-order list without deleting
installed folders. Item delivery, teleportation and uncached native discovery
require a connected game. Cached data does not install
missing mods or establish that an item can be spawned.

## Player coordinates in game

Enable **Quick Settings → Display → Game HUD → Show player coordinates in game**.
The horizontal readout shows **X/Y/Z**, then **Pitch/Yaw** in Unreal's order.
It defaults to the bottom-right, uses game world units and updates twice per second.
Missing/stale character data hides it. It is passive and takes no game input.

Use [HUD settings](MOD-MENU-2-AND-HUD.md) to position supported HUDs. Minimap
zoom, player-follow lock and position lock are separate saved controls.

## Startup loading indicator

**Show game startup indicator** displays the alternating Dragonwilds/RuneSchema
logos, native spinning wheel, startup stage and optional mod tips. It needs a
usable game window and bridge. It follows startup checkpoints, not the intro
video's end; the unsuccessful post-intro timing change is excluded.

The indicator closes when registration and menu/world handoff are ready.
It shows activity without inventing a percentage, respects reduced motion and
takes no input. Its saved HUD placement is retained; startup data is read once
per second independently of animation. It also works when Helpy uses a regular
standalone window.

## Use Helpy over the game

Enable **Settings → Helpy → Display → Window & overlay → Game overlay** and
**Native in-game presentation**. F2 opens/hides the panel in the assigned game;
**Hide** returns input. Mouse, keyboard and controller input are captured while
an interactive HUD is open.

Native presentation supports exclusive fullscreen. Its supported DX11, DX12,
OpenGL and Vulkan paths have separate readiness checks. Adjust panel size,
interface scale and background opacity in Display. Resize keeps the overlay
request; it does not permanently switch to a desktop window.

Vulkan requires this runtime's **Vulkan startup adapter** enrollment and a game
restart. It does not change the game's graphics API. Desktop presentation is an
option for windowed/borderless games; disable Game overlay for a regular window.
See [native overlay setup and limits](NATIVE-OVERLAY.md).

### Controllers and offline access

Xbox, PlayStation and Nintendo navigation/glyphs support menus, Item Bay, map
controls and text entry. A manual glyph override and alternate shortcut are
available. Driver/connection differences and Windows/Steam Guide handling still
need hardware testing. See [controller controls](CONTROLLER-NAVIGATION.md).

## Quick Start readiness

Choose **Quick Launch**, select the native character/world and **Save launch
options**, then restart. Hold Shift in the game to use normal startup.
Standalone QuickLoad conflicts, ambiguous saves and unsupported contracts leave
the normal menu available. Status in Quick settings explains why automatic entry
is waiting. Quick Start is separate from Save Bypass.

## Server access with a world PIN

A server's local Helpy or its owner's client can save player authorization,
authorize all connected players, or enable automatic authorization. Saved grants
record the server-observed character, account name and platform. Native Admin
is a separate tab and permission.

Alternatively, a host can enable PIN access and its permitted item/teleport
actions. A client joins the world, opens **Settings → Server access**, submits
the PIN and waits for **Client-server authority bridged**. The server validates
and executes requests for that character. Quantity, identity and ground checks
remain enforced; an accepted request is not a confirmed delivery.

Keep host settings private. PIN sessions are temporary; saved player grants
persist independently. See [access setup](SERVER-ACCESS.md) and
[server controls](servers/helpy-control.md) for revocation, persistence and role details.

## Saves & Cleanup

Open **Saves & Cleanup** on Home to go straight to the Cleanup Log. The same
view is available under Items. Choose a character event and select one or more
records. Right-click a row or open **Actions** to change the selection's
restore settings, copy an ID from the row menu, or review a deletion.

- **Auto** restores a kept record when its ID is available. After two load
  attempts with a missing ID, **2/2** waits for confirmed registration.
  Returning IDs resume automatically. Incomplete registries and startup
  inspection do not count as attempts.
- **Hold in RSSaves** keeps the selected records even if their IDs return.
  Choose **Restore automatically when available** to clear the hold and reset
  the counter. The global Recovery Vault item hold still applies.
- **Edit quantities and XP** sets values on matching stacks and skills still
  held by RSSaves. Clear either checkbox to leave those values alone. Stack
  increases require a verified live limit. Higher XP already in the character
  save takes precedence at restore. A backup is written before the edit
  commits. The receipt still shows the original values.
- **Delete selected from save** and **Purge All From Save** require confirmation.
  A purge applies to the selected IDs across that character's kept records
  and matching saves. Helpy backs up each changed character file, updates
  Steam/Epic files and queues Game Pass changes for the next load.
  Let the operation finish before closing Helpy. If an update fails, some
  changes may already be saved. Refresh the log and retry.
- **Delete Log Entry** removes the receipt only. World log actions never
  delete world buildings.

## Registry notification preferences

Routine registry synchronization is quiet by default but remains in history/logs.
Enable **Show routine registry synchronization notices** under Diagnostics for
toasts. Warnings and blocked operations retain their own notification behavior.

Cleanup notices use plain language: **Removed X records from uninstalled mod: X**,
or **Removed X records** when ownership is unknown. Notifications supports clearing
all entries. Matching-version hotfix releases can be reviewed and applied with
the game closed; see [notifications and hotfixes](HELPY-NOTIFICATIONS.md).

## Optional Game Pass game log

Under **Diagnostics → Evidence → Options → Game Pass game log**, save a logging
shortcut or copy the launch command. Restart through that shortcut to request
`-log` and `-ABSLOG`. Shipping builds may still suppress native logging.

The default target is the runtime's AppData diagnostics folder. Game and EOS
streams read it when available. **Keep logs in UE4SS (next launch)** changes
RuneSchema/Helpy log locations; recreate older game logging shortcuts afterward.
The toggle does not change other launchers' command lines.

## Direct delivery and player marks

Right-click **Give** can be used with a populated cart. It waits for an existing
background validation request, then submits the direct selection once without
consuming or changing the cart. A queued request is canceled if its recipient
disconnects or the world changes. An unconfirmed delivery is never retried
automatically; check the recipient's inventory before submitting again.

Character marks stay saved locally while an owned-player networking bridge is
unavailable. RuneSchema warns once and retries with a delay up to 30 seconds;
it reports recovery when forwarding resumes. Host and client need compatible
RuneSchema networking components for synchronization. A request that was sent
but not acknowledged still reports a separate failure. Mark synchronization
does not require an administrative item-delivery PIN.

## Responsiveness and background work

The default UI limit is **60 FPS**, adjustable from **15–144**. Hidden windows do
not render; unfocused windows use a lower rate. Windows' animation preference
controls transitions. Cache reads, searches, notifications and game requests use
bounded background work rather than blocking input.

Caches and profiles stay in per-runtime AppData. By default, Helpy's diagnostic
folder keeps a rotating 2 MiB desktop log and one previous file. Overlay status
changes use RuneSchema.log: [RS-OVL-001/002/003](ERROR-CODES.md#rs-ovl-002).

## Repair RuneSchema

Close the assigned game/server. In Helpy, open
**Tools → Utilities → Repair** and press **Repair**. The console checks required
base files against the exact installed version's verified GitHub release ZIP.
Missing/changed base files are replaced; user mods, settings, saves, caches and
UE4SS are outside its scope.

Repair keeps previous files and a receipt in the AppData tool job folder.
Failed writes roll back; any rollback problem includes its backup path. Locked
files or unavailable/unverified packages leave the installation unchanged.

## Validation boundary

Use matching core, bridge, application and plugin files. The UI and cached
metadata do not bypass server authority or native gameplay checks. Test results
and remaining platform/hardware limits are listed in [candidate status](RELEASE-1.0.md).

## Stable world map and selectable zones

Helpy opens the normal world map using the game's map alignment. Discovering a new native region updates its name and boundaries in the zone dropdown without expanding, refitting or replacing the world overview. Temporarily unloaded actors, empty snapshots and enumeration changes retain discovered regions for the current game session. A new game generation clears that discovery state.

Use **Choose a zone** for Scorned Wilderness, native region close-ups and installed mod maps. **World map** returns to the normal overview. **Follow player** pans within the selected map and never switches zones when a player leaves its bounds. **Find player** remains an explicit action that can open the player's zone.

Use **More** to control the party panel, player pins and chest markers. If a refresh fails, Helpy keeps the last readable map and its alignment while it retries. Live markers and travel permissions return with fresh data. The map discards its previous session data on a world change.

Player, location and marker filters remain available. Choosing or viewing a map does not stream distant zones, edit saves, or remove valid mod locations.

## Home Quick Actions and save recovery

Home **Quick Actions** opens with common switches for Save Bypass, advanced logging, session-log archives, automatic reflection mappings and authoring tools. All existing quick-setting groups remain available in the same panel, including display, startup, cache, performance, saves, HUD, controllers, topics and help. Changes preserve unrelated settings and use the existing backup and concurrent-edit checks.

Automatic retry of rejected character loads already exists when RSSaves can prepare the retry. The separate **Save Bypass by default** option is stronger than protected failure-only fallback and retains its confirmation and backup guidance. Neither setting repairs arbitrary malformed character JSON.

The RSSaves waypoint fix preserves the current `MapCustomization.WaypointLocation` vector instead of unioning old coordinates into it. Recovery snapshots exclude malformed waypoint vectors. Restore and bypass merges accept only three finite numeric coordinates and can recover a missing or malformed vector from a valid same-character prior save. Valid current vectors, including a zero reset, take precedence. Other map data is preserved. Existing corrupt vectors without a verified valid prior value are not silently truncated or replaced with invented coordinates. Retain the original and validate any repair separately.

Mount auto-unlocks now bind the native ownership parameter by reflection, grant only after a confirmed locked result, and verify ownership afterward. An unreadable ownership query stops the grant and logs once instead of repeatedly firing mount-unlock events on XP/quest callbacks. Existing unlock and equipped-mount save fields are preserved.
