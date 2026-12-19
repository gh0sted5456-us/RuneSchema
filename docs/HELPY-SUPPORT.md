# Helpy support

## Open Helpy

- **From Windows:** Open the Steam or Game Pass Helpy shortcut, or run
  `RuneSchema/Helpy/Helpy.exe` from the matching game installation. Each
  runtime has its own cache and settings.
- **From Dragonwilds:** Press the configured Helpy shortcut. The default is
  **F2**. When the game connects, the platform and connection badge identify
  the runtime Helpy is using.
- **Choose a view:** Go to **Settings → Helpy → Display** for the game overlay,
  native presentation, opacity, size, and interface scale. Choose the
  separate window for desktop browsing. [Overlay setup](NATIVE-OVERLAY.md)
  explains renderer support and troubleshooting.

The footer shows the controls for your current input. In controller mode, use
the displayed triggers for sections, bumpers for panes, and the face buttons
for Select, Back, and Actions. Change bindings under **Settings → Helpy →
Controllers**. [Controller guide](CONTROLLER-NAVIGATION.md)

## Items, carts, and Vault

![Items with the search, source filter, item results, and cart](experimental/assets/helpy-support/items.png)

**Items & Vault** combines the **Item Browser** and **Vault** into one workspace:

1. Open **Items & Vault** → **Item Browser**. Search by display name, PersistenceID, or boolean query (`OR`, `NOT`/`-`, `"phrases"`), and narrow with category, source, or right-click **View family** / **Show Mod Family** filters (families load immediately from known items while live results merge in).
2. Cached hits appear instantly while connected searches automatically merge in uncached live items (such as vanilla runes or newly mounted mods). Drag an item to the cart or enable **Select multiple**, pick cards, and choose **Send to cart**.
3. To deliver one item, open its actions and choose **Send to player** (or **Send to Vault**). To deliver a cart, select a recipient and use **Give items**.
4. Switch to the **Vault** tab to manage shared 60-slot Vault boxes, **freely edit item quantities** (`1–10,000` in the Inspector or right-click menu), use **`+ Add Items`** to deposit items directly into a box, transfer items between characters, or manage **Worlds & Backups** and **Character & Saves** (including safe **Delete World**, **Delete snapshot**, and **Delete save** actions with confirmation dialogs).

**Reviewing Vault transfers**

Use **Items → Item Vault** to search the character inventory, Vault boxes and Recovery. Combine category, source, tag and status filters in Vault or Recovery. **Unverified** means Helpy hasn't matched the item to a catalog path yet. A catalog that is still loading can also produce this status.

Drag an item or selection over its destination to preview it. Release to stage the move. Blue outlines mark deposits, green outlines mark withdrawals and red outlines mark trash. The preview shows the item name and quantity. Click a staged preview to undo that item, or use **Cancel** to clear the queue. **Confirm** includes staged items hidden by a filter.

Cached items, pictures, carts, and Vault boxes can be browsed while Dragonwilds is closed. Live delivery needs a connected game and permission. **Refresh search** checks for new matches when the game is connected. [Delivery guide](ITEM-DELIVERY.md)

## World map

![World map with transport outlines, zone picker, and Party pane](experimental/assets/helpy-support/world.png)

- **Left-click** a zone on the world map to open its close-up. **Right-click**
  for map actions. Drag to pan and use the mouse wheel or zoom control to
  zoom. **Fit map** resets the current view.
- **Transport outlines** adds region boundaries to the plain map. Use
  **Filters → Portal and region landmarks** to show or hide map pins separately.
  When choosing a teleport destination, check the coordinate strip for landing cautions.
- **Find player** centers on your character. **Follow player** switches to the
  character's current area until you pick a different one.
- Open **Scorned Wilderness** for its separate artwork and coordinate
  space. Click the map to select X/Y coordinates. Available travel actions
  use the host's confirmation and ground checks.
- **Automatic region cleanup:** Helpy automatically prunes old or unloaded
  attached regions from its mod-map cache when mods are disabled, uninstalled,
  or reconciled against a live game session.

![Scorned Wilderness in its own coordinate view](experimental/assets/helpy-support/scorned.png)

## Mods, caches, and recovery

| To do this | Open |
| --- | --- |
| Inspect RuneSchema or UE4SS mods, stage their order or enabled state, and see available licenses | **Mods → Management** |
| Review the server's reported mods and compare versions | **Mods → Management → Server comparison** |
| Build caches for the enabled RuneSchema mods | **Mods → Cache enabled mods** or the action on **Home** |
| Build an individual mod cache or prepare a package | **Tools → Utilities → Authoring tools** |
| Verify and repair RuneSchema's base files | **Tools → Utilities → Repair**, with Dragonwilds closed |
| Edit a compatible mod's settings | **Mods → Mod Menu 2**, with the activation key and option enabled |
| Review, restore, or safely delete character/world saves and snapshots | **Items & Vault → Vault** (**Worlds & Backups** / **Character & Saves**) |

Mod changes apply the next time the game launches. Mods can also cook
`RuneSchema/<subloader>/*` folders (including `/movies` `.bk2` videos) directly
inside their `.pak` archives while loose `mods/<Mod>/<subloader>/` files
cleanly append or override on top. Offline Mod Menu 2 writes supported settings
to the mod's declared config. Buttons and features that depend on a live
character or running game are available when connected. Save Recovery records
which mods were active at the time of a snapshot. World recovery is an opt-in
setting.

[Mod and loader controls](MOD-METADATA-AND-CONTROLS.md) ·
[Mod Menu 2](MOD-MENU-2-AND-HUD.md) · [Save recovery](SAVE-RECOVERY.md)

## Find a setting

![Helpy settings Topics tab with separate Clone and Recipes switches](experimental/assets/helpy-support/topics.png)

Open **Settings → Helpy** and choose a tab across the top.

| Tab | Controls |
| --- | --- |
| Display | Window mode, overlay presentation, size, opacity, and scale |
| Startup | Auto-start, tray behavior, and the Helpy shortcut |
| Cache | Cache-first browsing and background content discovery |
| Performance | Frame-rate options and resource or UE4SS diagnostics |
| Saves | Launch behavior, cleanup and recovery options |
| HUD | Position and configure supported in-game HUD elements |
| Controllers | Input mode, device bindings, glyphs, pointer and touchpad |
| Topics | Advanced controls and links for Items, World Tools, Diagnostics, Mods, and Save Recovery |
| Help | This guide, diagnostic code reference, and bug reporting |
| Mod Menu 2 | Activation and shortcut settings when the plugin is unlocked |

Use the left settings column for **Server access**, **RuneSchema**,
**Appearance**, **Diagnostics**, **Backgrounds**, **Updates & runtime**,
and **Workspaces**.

## Updates and diagnostic codes

![Notifications Updates showing an example stable release alert and download links](experimental/assets/helpy-support/notifications.png)

**Notifications → Updates** shows stable RuneSchema releases, game updates,
and cache changes. A stable release notice links to GitHub, Nexus Mods, and
CurseForge. Check manually from **Settings → Updates & runtime → Check now**.
An emergency hotfix uses its own review flow.

Enable **Diagnostics** from **Settings → Helpy → Topics → Diagnostics** if
it is hidden. Open the affected session and look for the code beside the
event. The [complete code reference](ERROR-CODES.md) explains each code.

| Code | What to check |
| --- | --- |
| [RS-OVL-002](ERROR-CODES.md#rs-ovl-002) | Native overlay could not open. Check the current display and overlay status. |
| [RS-UI-002](ERROR-CODES.md#rs-ui-002) | Standalone Helpy could not start. Verify the executable and its companions are in the selected runtime folder. |
| [RS-PLUG-002](ERROR-CODES.md#rs-plug-002) | A plugin manifest points to a missing DLL. Check the plugin's files against the package. |
| [RS-CACHE-003](ERROR-CODES.md#rs-cache-003) | The cache and installed content differ. Refresh or rebuild for the matching runtime and mods. |
| [RS-NET-001](ERROR-CODES.md#rs-net-001) | Client and server content differ. Check **Mods → Server comparison**. |
| [RS-SAVE-005](ERROR-CODES.md#rs-save-005) | A snapshot or recovery needs review. Read the recorded issue before attempting another restore. |

## Get help

![Helpy Help tab with the illustrated guide, diagnostic reference, and bug report](experimental/assets/helpy-support/help.png)

Open **Help** from Home or the sidebar (just like **Wiki**) to browse Helpy's
GitHub Pages documentation directly in Helpy's in-app browser — working in both
desktop and game-overlay modes — with one-click shortcuts to **Helpy Guide**,
**Docs Home**, and **Diagnostic Codes**, plus automatic offline fallback to the
bundled guide. You can also reach it from **Settings → Helpy → Help**.
When reporting a bug,
include the RuneSchema and Helpy versions, Steam or Game Pass, UE4SS build,
reproduction steps, and the relevant code or log excerpt. For an overlay
issue, include the game display mode and input device. Review logs for
personal information before sharing.

[Report a bug on Nexus Mods](https://www.nexusmods.com/runescapedragonwilds/mods/570?tab=bugs)
