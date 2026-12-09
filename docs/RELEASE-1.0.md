# RuneSchema 1.0

Build **1.0.0.J00003** is the promoted baseline for `main` and `experimental`.
It requires UE4SS v4.0.0 or newer. The Vortex and manual distributions contain
the matching RuneSchema/Helpy runtime; UE4SS is a separate prerequisite.

## J00006 Game Pass PC Direct Connect (experimental)

- Restore the native **Play → Online → Direct** tab on Windows Game Pass.
- Adjust only the verified native Direct-tab rejection after the online checks;
  keep native sign-in, privileges, content restrictions and server join handling.
- Leave Steam/Epic and dedicated-server processes unchanged. If the native
  function or branch context differs, leave the restoration inactive.
- Retain all J00005 badge-preservation corrections below.

See the [experimental Direct Connect guide](experimental/GAMEPASS-DIRECT-CONNECT.md).

## J00005 badge preservation (experimental)

- Preserve `Progress.SpellsNew` during automatic and explicit orphan cleanup.
  Historical NEW badges can outlive the spell definitions that created them;
  missing from the current spell registry is not evidence for deleting them.
- Recover canonical badge IDs already kept by RSSaves even when spell registries
  are incomplete or no longer recognize those IDs. Keep unrecognized malformed
  records in RSSaves. Recovery does not unlock or equip spells, move radial
  slots, or add duplicate badges on subsequent loads.
- Keep complete-registry validation for `SpellsUnlocked` and `SelectedSpells`.
  Both the early selected-file and later load-payload cleanup use this policy.
- Regression checks cover 44 unindexed badge IDs, repeated cleanup, explicit
  cleanup, recovery without a live registry, duplicate kept entries and
  malformed kept entries. Native missing-piece and mount checks are retained.

J00004 broadened the utility/combat registry but still removed historical badges
that neither registry indexed. J00005 corrects that remaining cleanup rule.
The additional native map region still needs live boundary/artwork verification.

## J00004 corrective candidate (experimental)

- Certify both utility-spell and combat/ability registries before cleaning spell
  progress. Preserve native ability-only `SpellsNew` badges and radial slot
  positions. RSSaves keeps removed spell IDs and can restore badge-only records
  once the complete live registry recognizes them; it does not invent unlocks.
- Treat the native `MountEquipped: "None"` value as no equipped mount. Preserve
  it during cleanup, retire erroneously kept sentinel records without equipping
  anything, and allow a verified kept mount to restore into an empty selection.
- Select ChemBoy1 extension v1.3.2's `runescapedragonwilds-root` Vortex mod type;
  create `RSDragonwilds/Content/Paks/~mods/.keep` and document **Root Folder** as
  the fallback for existing installations still marked **Default**.
- Existing missing-building preflight remains in place: fixtures verify that
  removing an unresolved mod piece preserves the vanilla platform, unrelated
  pieces and valid links, then restores kept pieces without duplicates when the
  definition returns. This is not certification of every real-world save.

RSSaves' complete implementation is tracked under
[`source/rssaves`](https://github.com/gh0sted5456-us/RuneSchema/tree/main/source/rssaves),
including its tests, examples and notice. Keep RSSaves data and pre-cleanup
backups when investigating an earlier cleanup; do not replace an entire
character just to recover a badge.

<span id="pending-changelog"></span>

## Changes in 1.0

- **Wine-compatible registry welcome `1.0.0.J00003`:** replace Cabinet compression with pinned, bundled miniz and a versioned zlib welcome. Keep server-order sync enabled and all proof/bounds checks. Windows retains v1 decode support; Wine rejects legacy XPRESS safely. Update both client and server. Regression fixtures cover independent zlib/XPRESS encoders, corruption, truncation, trailing bytes and large registries; live Wine acceptance remains pending.

- **Plugin item-operation gating `1.0.0.J00003`:** general plugin requests can run while item-ID synchronization is pending. Only item grant/destroy services require the server-verified connection IDs; sender ownership, capabilities, delivery pauses and native contracts remain enforced. Regression checks cover pending, matched and lost parity, local requests and transport wiring. Live multiplayer acceptance remains pending.

- **Dedicated building authority candidate `1.0.0.J00002`:** enable the existing pre-join server registry-order negotiation on verified executable layouts, add the uniquely matched Luminance Steam/Game Pass/server welcome sites, and read the authority snapshot when a connection is welcomed. Clients retain native IDs and append their extra definitions after the server's entries. Unresolved building acknowledgments now back off to ten-second retries instead of stopping after the initial window. Regression controls failed before the fix and pass afterward, including reordered shared buildings with a client-only extra. Current-build live server/client placement acceptance is still required; update both sides together.

- **Nexus installer candidate `1.0.0.J00001`:** current framework, Helpy and plugin versions are aligned. Vortex asks Player or Server first; players choose Steam or Game Pass, Steam players choose Windows or Linux/Proton, and servers choose Windows or Linux (Windows server under Proton/Wine). Separate Steam and Game Pass manual packages contain the complete `RuneSchema` folder, ready to copy into the target UE4SS `Mods` folder. All packages exclude personal mods, runtime state, activation keys and UE4SS hosts/proxies/signatures; install a compatible UE4SS 4.0 setup separately. This is private upload staging, not a public release or a claim of live acceptance on every platform.

- **Common UE4SS loader trial withdrawn:** the user reported that the WinMM trial did not work. Previous Steam/Game Pass `dwmapi.dll` and dedicated `version.dll` loader/host pairs were restored with matching hashes; the failed preview was archived and removed from the private deployment manifest. Static export/forwarding checks did not establish runtime startup compatibility.
- **Dedicated UE4SS host/loader rollout:** rebuilt upstream 4.0 host paired with a `version.dll` proxy for the inspected server's actual `VERSION.dll` import. Proxy forwarding, all ten installed native mod import contracts and deployment hashes passed; server boot/join acceptance remains pending. The private server-only unit stays outside default client layouts.
- **Luminance mod-author migration guide:** [Steam, Game Pass and servers](modders/luminance-migration-steam-gamepass.md) records the sampled schema/API changes, corrected inherited equipment shifts, content/native lanes, cooked import repair, UE4SS host/proxy separation and remaining live checks.
- **Game Pass native logging launcher parity:** saved shortcuts and copied commands now use the same package launch helper/fallback as the logging button and retain the isolated native-log arguments.
- **Game Pass Luminance native compatibility:** wearable hide-cache evaluation and the enum-returning player-state loader use verified WinGDK variants. Older patterns and paired return-gate checks remain in place.
- **Equipment curve tables:** all reflected JSON loaders accept the old held-equipment power/damage field names when the live schema exposes curve handles, and convert the two retired stock `DT_PlayerWeaponPowerLevels` / `DT_PlayerDamageNegation` references to their `CT_` replacements. Custom paths are retained; unresolved objects/fields are rejected before writes. Cooked assets require separately verified container repairs.
- **Ground collision before movement recovery:** a missing ground hit, trace failure or expired settle timer no longer releases the movement lock. This shared reflected path applies to Steam and Game Pass.
- **Helpy game map:** live game regions drive the zone picker, hover labels and outlines; artwork caches distinguish installed game builds, imported art no longer suppresses native capture, and native layer orientation is preserved. Region contracts and map GPU fixtures are verified; current-build live game confirmation is pending.
- **Verification limits:** current-build live Steam/Game Pass map acceptance is pending. Full-size and minimum-size map scenarios passed before the broader UI fixture stopped at the separate Items clone-visibility assertion; the full UI suite is not reported as passing.

- Optional [local automation channel](AUTOMATION-CHANNEL.md) for your own tools on the same PC, such as an MCP server for your dedicated server. It is off unless `settings/automation.json` turns it on, accepts only same-user local connections and carries the same tool requests as Helpy's desktop window, without plugin services.

- **World mods in Helpy.** While you're in a world whose host sent its RuneSchema mod list, Helpy's top bar shows **World mods match** or how many mods are mismatched. Home shows a banner when the host's mods and yours differ, are missing or disabled, because that can give you and the host different item and content IDs (wrong items, disconnects). The Mods page's **Server comparison** tab shows the count.
- **One bad file no longer hides the rest.** A file that can't be read or parsed is reported, and every other file in that mod's folder still loads. `.JSON` in capitals now loads; macOS `._` files, `~$` temporary files and hidden files are skipped.
- **Live reload:** editing a file in a subfolder reloads the right folder; editors that save through a temporary file trigger a reload, after a short pause so half-written files aren't read; editing one spawns file no longer drops the mod's other spawns.
- **Raw tables:** a key such as `"Axe_*"` now edits only the rows it matches (`"*"` still means every row). Numbers that don't fit a field (2.5 into a whole number, 300 into a byte) are rejected with the field's name instead of being cut short. Misspelled nested keys are reported once.
- **NPCs, quests and spawns:** a numeric `Id` rejects only that entry; ids with spaces are rejected at load, because they could never be found; hidden dialogue records no longer count against the 128-quest limit; conditional spawns no longer scan every actor each second.
- **Composite tables:** rows added to or edited in a parent table now reach composites that were already built from it, such as new player attributes in `DT_Attributes_Player` reaching `DT_Composite_Attributes_Player`. Targeting a composite without a `_Common` parent names its parent tables in the error.
- **Skills:**
  - A misspelled `Function`, `Where` or `Subject` is now reported once instead of silently never firing. Native functions are checked at startup.
  - A `GrantXP` action that the game refuses reports why.
  - A perk whose asset wasn't loaded yet starts working once it loads, instead of staying off until restart.
  - A missing asset no longer stalls the game on every hook call: lookups are cached, and a blocking load is retried at most every 30 s.
  - `Nearby` and `Others` targets reuse the player list for 2 s instead of scanning every object on each trigger.
  - A caster without a pawn still gets its own `Self` target.
  - Spell-XP rules re-check their table on each cast.
  - XP sources and triggers can't be installed twice.
  - One noisy rule can no longer use up every other rule's warnings.
- **Helpy items:**
  - Search as you type is on by default and remembered.
  - A plain search shows matching items Helpy already knows straight away, and the game's reply replaces them.
  - Pages load in larger windows (64, then 48 rows), and the game answers up to 4 queued item queries per frame instead of 1.
  - Item icon fields are looked up once per item class.
  - Per-frame search filtering no longer rebuilds the hidden-mod list.
- **Plugins in the HUD:**
  - Opening a plugin page, or launching Helpy a second time, opens it in the game's HUD instead of forcing Helpy's desktop window.
  - An open that arrives while the game is still connecting waits up to 5 s for the HUD.
  - A HUD plugin that registers late, or a renderer that takes over a minute to appear, no longer turns the HUD off for the session.
  - Grand Exchange and other companions get 60 s for a cold start, are started again once if they quit while opening, and don't report "stopped drawing" when you return to their page.
- **Faster loading:** the merged registry is parsed once instead of four times; journal and lore registration looks up its subsystem once per lane; composite tables are found with one object scan.
  - All single-phase loaders (enums, NPCs, dialogue, events, quests, equipment, effects, Niagara, vendors, journals, skills, courses, spawns, strings, raw tables, recipes, registry) skip boot phases they don't use, before looking for their mod folders.
  - Each mod's `ID.txt` and `mod.json` are read once per boot instead of once per phase.
  - Raw tables ignore data tables that no mod targets before doing any string work, and registry patches are indexed by table.
  - Registration shares one class scan per pass, and recipe ingredient items and placement tables join the startup prefetch.
- **Helpy item lists while they fill:**
  - Each new page is merged into the list instead of copying, filtering and sorting every row again.
  - Each row's search text is folded once.
  - Saved item caches only append new rows.
- **Helpy icons & per-page streaming:**
  - Whole pages prefetch in parallel: visible items queue at high priority and the rest of the current page prefetches at normal priority so disk checks and Unreal async loads run together across the page.
  - Cold icons in a batch issue one combined `PrefetchCookedAssets` plan instead of trickling 1-by-1; up to 16 icons stay active in flight (4 ms tick budget, 1.5 s cold-load fallback, 12 s texture warm-up window, up to 10 blank retries).
  - Disk cache misses drain in a single frame without consuming GPU texture upload slots, and a disk-busy or cooling icon never blocks ready icons behind it.
  - Transient timeout/mailbox errors use per-icon cooldowns, 5 retries, and automatic 8 s recovery (`RetryAt`), while a 15 s pending watchdog and `"World changed"` resets prevent orphaned slots from deadlocking icon loading.
  - Item searches and icon requests use separate threads in Helpy (`IconSubmit {Icons:[...]}` batches of 8, 128-reply ring buffer, ~12 s mailbox tolerance).
  - Saved icons load in batches of 32 on one reader thread, stay queued for 0.5 s while scrolling, and touch file timestamps once per session.
- **Game-side item queries** reuse the source plan, plugin roots, scope strings and per-class item facts between pages, and skip repeated path and object lookups for items already seen.
- **World map additions:** mods can register map areas (for example islands beyond the vanilla map, with an optional PNG) and markers, from Lua (`RuneSchemaMap`) or plugins (`MapRegistry`). Helpy shows each area as a map tab, widens the overview to include it, shows the markers, and accepts travel and map placement inside registered areas. The game's own map is unchanged. See [World map additions](MAP-REGISTRY.md).
- **HUD and plugin pages:**
  - A plugin page opened while Helpy is still starting opens once its window exists.
  - Companions bind to the window of the process Helpy started, falling back to class and title. They receive `--helpy-session <pid>.<nonce>`.
  - HUD input handles as many events as fit in 4 ms per tick (was 8), and a failing handler's error goes only to its own mod.
  - The mod menu checks for open requests every 250 ms, and allows 15 s of silence before reporting itself inactive.
  - Startup intro HUD stays sticky across initial game load and cleanly hands off once the world/menu settles.
- **`[loaderLogging]`** in `settings.ini` turns on one loader's routine per-file, per-entry and per-hook lines. Every loader is off by default, so the log keeps summaries, warnings and errors. Skill hook and trigger lines are now only logged with `skills = true` there, and `skillFunctionWatch` logs one summary line instead of one line per function.
- **Retired `RuneSchema.DeveloperTools`:** removed the bundled Developer Tools / DevMenu plugin while keeping `RuneSchema.ModMenu2` and Helpy's authoring tools intact.
- **Character Select `AchievementWarning` layout:** relocated the achievement warning banner to the top-left of the Character Select screen so extra modded skill rows never collide with it.
- **UE4SS Lua off-thread async safety:** `packages-loader.lua` shims `LoopAsync`, `ExecuteWithDelay`, and `ExecuteAsync` callbacks onto the game thread so companion Lua timers cannot crash inside `UObject` calls.

Built against UE4SS v4.0.0. Not yet tested in game.

**For players**

- Needs UE4SS v4.0.0 or newer. UE4SS 3.0.1 cannot load this build. See
  [UE4SS build identity and compatibility](INSTALLATION.md#ue4ss-build-identity-and-compatibility).
- One Vortex FOMOD archive covers Windows (`Steam / Epic / Dedicated Server (Universal)` → `Win64/ue4ss/Mods/` and `Xbox Game Pass (WinGDK)` → `WinGDK/ue4ss/Mods/` with UE4SS signature check helper) and Linux/Proton (uncompressed DLLs + `proton-setup.sh` and `use-ue4ss-dwmapi.sh`). See [RuneSchema and Vortex](VORTEX-INSTALLATION.md).
- The Linux/Proton choice installs uncompressed DLLs, now including Helpy's
  DLLs, which the Wine variant previously left compressed.
- [RSSaves](RSSAVES.md), J4SSaves 1.3.2 bundled as a RuneSchema plugin. It keeps
  using `%LOCALAPPDATA%\J4SSaves` and the `"J4SSaves"` save section. If the
  standalone J4SSaves is still installed, RSSaves stands down. Its options are
  RuneSchema settings (`[rssaves]`, on the Saves tab in Settings Menu and Helpy).
  J4SSaves' `settings.json` values are copied in once.
- Removing a skill or item mod no longer loses that progress. The skill XP and
  whole item records that RuneSchema's pre-load cleanup removes are kept with the
  character by RSSaves. They come back when the mod is installed again. See
  [When you remove a mod](RSSAVES.md#removed-mods).

**For mod authors**

- New [`spells` (Utility Magic) loader](reference/loaders/spells.md) ([how-to guide](modders/utility-spells.md)): register custom Utility Magic spells (`NewSpells`) or patch vanilla rows (`UtilitySpells`, `Combinations`, `DetectionFX`, `RequirementText`), link spell unlocks directly from skill perks (`OwningPerk`), and enroll custom `UtilitySpellPlacementVisualizer` subclasses across custom regions. Includes certified `UtilitySpell` SafeSave cleanup for `SpellsUnlocked`, `SpellsNew`, and the 48-slot positional `SelectedSpells` array.
- New [`skills` loader](reference/loaders/skills.md) ([how-to guide](modders/custom-skills.md)): define skills either as pure JSON (`NewSkills`) or cooked `SkillData`, grant XP from hooked game functions (`XPSources`, `XPFromSkills`, `SpellXP`), and wire `Perks` and `MinorPerks`. The
  [skill probe](https://github.com/gh0sted5456-us/RuneSchema/tree/experimental/tools/skill-probe)
  finds hookable game functions.
- New [`regions` loader](reference/loaders/regions.md) ([how-to guide](modders/custom-regions.md)): register custom islands and areas with native `MapRegion` banners, `RegionBridge` far-region NavMesh/weather/UtilityMagic/ground safety, and `$MainlandAttachment` / combined `Atlas` maps in Helpy.
- **Bink 2 (`.bk2`) videos & movies** ([how-to guide](modders/bink-videos.md)): play custom `UBinkMediaPlayer` `.bk2` clips from Skill Perks (`Video`), Utility Spell unlocks (`Unlock.Video`), Quests/Objectives, and Events/Boss Intros.
- Soft object paths with a sub path (`Package.Asset:SubObject`) are read and
  written in the engine's UTF-8 form, which Dragonwilds uses.
- Cooked native families (trees, farm plants and others) declared in a PAK now
  enroll at startup. Before, they were refused because UE4SS had not yet
  recorded the game thread.
- Writing `settings.jsonc` no longer overruns a buffer in the JSON writer.
- Plugins can export `RuneSchemaPlugin_OnLuaStart` to run when each UE4SS Lua
  mod starts. RSSaves adds `RSSaves*V1` Lua functions and C exports beside the
  J4SSaves names, which keep working.

## 0.9.0.8 pre-release

[Downloads and verification limits](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/docs/RELEASE-0.9.0.8.md). This includes the
0.9.0.7HF settings and saved Helpy authorization changes below.

- Settings Menu's verified server PIN unlock saves full Helpy authorization for
  the connected character using RuneSchema's existing authorized-player list.
- RuneSchema uses `sm.json` and typed INI editing; private settings are not mirrored.
- Saved Helpy administrators can manage RuneSchema player authorization in the
  same world. Native game-owner checks remain separate.
- Existing settings notifications push updated permissions to connected clients.

See the [hotfix downloads and changelog](https://github.com/gh0sted5456-us/RuneSchema/blob/experimental/docs/RELEASE-0.9.0.7HF.md) and
[setup and verification limits](SETTINGS-MENU-ACCESS.md).

## Changes since 0.8.0.3

### 0.9.0.8: registry isolation and save-entry protection · November 26

**For players**

- One broken declaration no longer makes a mod's other items disappear from your characters. A bad item path, section or catalogue page is now left out on its own, and everything else in that mod still registers and loads. Previously, one bad entry could unregister every item in that file or catalogue, and the game then dropped those items when your character loaded.
- A character whose saved state the game refuses is no longer entered with a fresh start. Before, RuneSchema accepted the refusal by default, so the character arrived with default quests and recipes, the opening cinematic played, and the next save wrote that over the real file. Now the character stays out of the world, its save is left alone, and the log shows `[SAVE-ENTRY][PLAYER-STATE][KEPT]`. Only the explicit **Save Bypass** setting enters anyway. See [Loading modes and Save Bypass](SETTINGS-INI.md#loading-modes-and-save-bypass).

**For mod authors**

- Each left-out part is reported as `RS-RGST-016` with its reason. See [When part of a document is invalid](COOKED-PAK-REGISTRY-MANIFEST.md#when-part-of-a-document-is-invalid).

### 0.9.0.7: Wiki, plugin tiles, Grand Exchange support, character sheet · November 20–21

This candidate collects everything since 0.9.0.3.

**For players**

- New `RuneSchema.Wiki` plugin: a **Wiki** tile that shows the real Dragonwilds wiki inside Helpy, including the native in-game overlay (captured into Helpy's panel, with clicks, scrolling and typing passed to the page). Plugin pages show Helpy's navigation as a bar across the top, so the wiki keeps its own left navigation. A page in Helpy's separate window now follows the window while you drag it. Type `rs wiki <name>` in the game console to open a page. See [Dragonwilds Wiki in Helpy](HELPY-WIKI.md).
- Helpy's optional web browser (off by default): a **Browser** tab beside the plugins with an address bar and its own profile. Turning on **Block ads** downloads uBlock Origin Lite from its official GitHub release, checks its SHA-256 and loads it into the browser only. Plugin tabs sit in the middle of the top bar, and the **i** shows each one's notice. See [Web browser in Helpy](HELPY-BROWSER.md).
- Plugin workspaces drawn by a companion app, such as Grand Exchange, now show at full opacity. Helpy's **Window opacity** and overlay opacity no longer let the desktop show through them, and Helpy shows its own "Opening..." message until the companion's first frame at the right size arrives.
- Plugin entries such as Grand Exchange are tiles on Home with their own icon and description, and sidebar rows with their icon, instead of a plain button above the tiles.
- Plugins can post into Helpy's notifications, with an in-game popup and an **Open** button for their own page. Notices appear under **Notifications → Plugins**; Grand Exchange can use this for sale alerts.
- Grand Exchange opens as its own workspace inside Helpy, with **Return to Helpy**. See [Grand Exchange integration](GRAND-EXCHANGE.md).
- The character sheet has four pages (Inventory & loadout, Appearance, Skills, Save data) and one draft bar for Review & export and Discard changes. Add Item Bay items to the draft with a quantity. See [Character sheet](experimental/CHARACTER-SHEET.md).
- The Item Bay shows why deliveries to your own character are off or paused by a mod, with **Turn deliveries on** for your own switch, and checks again before sending. See [Helpy delivery flags](HELPY-DELIVERY-FLAGS.md).
- Item search understands `OR` / `|`, `-word` / `NOT`, parentheses and "phrases", in the Item Bay, gear pickers and spawn tools.

**For mod and plugin authors**

- A `Host: "helpy"` plugin can ship as one folder under `Helpy/plugins/<Id>`: an optional in-game half (`GameEntryPoint`), RuneSchema content (`Content: true`), and calls from its Helpy half to services its in-game half registered.
- Owned plugin events (`helpy.plugin.event`) let an in-game half notify its own Helpy half and open its own route.
- An interrupted plugin update is recovered before plugin discovery, and the externally updated plugin folders are not scanned if the update lock can't be taken.
- New Helpy plugin UI: Home tile fields, a text box and host-owned web pages. Plugins can also post notices with `helpy.notify`. See [Navigation API](GRAND-EXCHANGE.md#navigation-api) and [Plugin notices](GRAND-EXCHANGE.md#plugin-notices).
- A mod can sign a time-limited **character exception** to its own delivery pauses. See [Character exceptions](HELPY-DELIVERY-FLAGS.md#character-exceptions).
- Core service `runeschema.item.snapshot`: a read-only, lossless record of one live item, for in-game plugin halves.
- Plugin server requests (in development): a plugin's in-game half can ask the server it's on to run the same plugin's server half, which can put items into the sender's inventory, a storage component on their character, or a world chest with `runeschema.item.grant`. Grants to a player run only while serving that player's own request; the plugin's own Helpy delivery pause is skipped then, and the player's switch and other mods' pauses still apply. Grand Exchange uses this to deliver on any server that has it installed. See [Plugin server requests and item grants](modders/PLUGIN-SERVER-REQUESTS.md).
- Core service `runeschema.item.destroy` (in development): removes one exact whole stack through the game's own destroy call, for in-game plugin halves that declare `item.destroy`. Helpy's Inventory workbench uses it for **Destroy stack…**: confirmed twice, your own character keeps its delivery gate, and through a server it needs saved Helpy access or the allowlist and acts only on your own character. `item.destroy` and `item.snapshot` also reach a mod's own storage on the character (`Scope: "Owned"` with its ObjectIdentity), so Grand Exchange can take deposits from its storage on a server; a remote player's character only while serving that player's own request. Failed server-request answers carry a `Reason` (`NotInstalled`, `NotReady`, `Invalid`, `Refused`). See [Exact item destroy](ITEM-DESTROY.md).
- Name-only engine hooks share one dispatcher, which cuts per-call overhead.

### Helpy data in AppData, Achievements plugin · November 19

- Helpy keeps its own files in `%LOCALAPPDATA%/RSDragonwilds/RuneSchema/core`: settings, theme, item groupings, downloaded artwork, your own backgrounds and fonts, and a copy of the licence bundle. The installed mod now holds only runtime files, plugin DLLs and the single licence bundle in `settings/licenses`.
- Runtime folders are named for the game binaries: `Win64` for Steam and Epic, `WinGDK` for Game Pass, and `Server` for a dedicated server. The first start moves the older `steam`, `epic`, `gamepass`, `server`, `HELPY`, `runeschema.profile` and `health` folders once, without copying or deleting. A folder in use stays where it is until a later start. See [Runtime folders](RUNTIME-LAYOUT.md).
- The dedicated-server apply script is built into Helpy.exe and written to `core/HELPY/tools` when you copy the apply command.
- Achievements are a Helpy plugin, `RuneSchema.Achievements`. It finds `achievements.json` in UE4SS mods as well as RuneSchema mods, so any mod can award achievements. Turning the plugin off in `plugins.txt` turns achievements off and keeps earned points. See [Mod achievements](MOD-ACHIEVEMENTS.md).

### Item Bay search fixes · November 17

- Added **Stop search** to the Item Bay controls. Stopping keeps the displayed results, selection, and delivery cart available and cancels further search requests.
- Fixed repeated searches when the Inventory Workbench or Character Studio Item Bay adopted a saved source, category, or **Show Mod Family** filter. Filter changes are applied and shared before the grid renders.
- A stopped search stays stopped when a saved filter changes. Rejected requests wait for an explicit retry instead of being resubmitted every frame.
- Search progress stays in Item Bay, and filtered Item Bay results stay out of Helpy's shared tool snapshot. Gear pickers use the unfiltered browse preview.
- Late replies from cancelled searches are ignored, and stopping an item search leaves AI and resource catalogue requests available.

### Helpy desktop, overlay, and settings

- Helpy runs as a separate desktop app with a system tray icon and a shortcut for each installed runtime. A desktop-launched session can stay open for offline browsing after the game closes. A game-launched session can close with its attached game or server.
- Settings, Quick Settings, Tools, and mod management share a two-pane layout with a category rail and independently scrolling controls. The rail can collapse or stay pinned. Startup, overlay, shortcuts, performance, and cache preferences are available from Settings.
- The themed game overlay has adjustable opacity, size, and interface scale. The desktop window and tray remain available. New settings default to native presentation, and existing window preferences are preserved.
- The overlay includes Direct3D 11, Direct3D 12, OpenGL, and opt-in Vulkan presentation paths. Changes address rejected resizes, 10-bit SDR target handling, Direct3D 12 frame submission, hybrid-GPU adapter changes, and stale cursor and panel pixels.
- Interactive overlays capture keyboard, mouse, and controller input and release it when hidden or disconnected. Passive startup, coordinates, and notification displays leave game input available.
- The welcome screen supports rotating platform and theme-colored RuneSchema logos, adjustable timing, and artwork crossfades. Windows reduced-motion settings keep the splash static. The in-app Help guide covers controls and troubleshooting.

### Controller and keyboard navigation

- Helpy adds automatic input-mode detection and selectable Xbox, PlayStation, and generic button glyphs. Controller input gives the welcome screen and Home an initial selection without requiring a mouse click.
- Triggers switch main sections, bumpers switch panes or tabs, and the D-pad moves focus. The left stick scrolls or pans. The right stick can move a pointer, click, and drag. Back returns through dialogs and panels.
- Controller actions cover Item Bay selection and quantity controls, cart drops, mod actions, Settings, Tools, and map panning and zoom. Text fields include an on-screen keyboard, including the server PIN field.
- The controller menu shortcut is configurable. Supported PlayStation touchpads have an optional pointer mode. Native overlay input is reacquired after focus returns.

### Item Bay, filters, and caches

- Interactive live checks continue sooner between slices. Learned-item writes preserve the newest observation, skip redundant settled repeats, and coalesce cached-search index rebuilds across live search slices.
- Item Bay can browse saved items and icons offline. The search bar groups source, category, family, and display-name filters. The display/internal-name switch preserves the current query, selection, and asset identity.
- Cached searches reuse prepared indexes and unchanged rows. Live searches reuse the mounted item index, and discoveries with valid asset identities are saved for later searches. Live work and cancellation run off Helpy’s UI thread.
- Downloaded records and icon packs remain available to the cache. Learned-item writes retry in order after a failure. Diagnostics report failed writes and discarded observations. Unchanged cache writes and repeated source-plan copies are reduced.
- **Refresh search** reruns the query with the active filters. Right-click an item to request a new in-game icon capture or refresh icons for its mod. Mod-wide icon refresh requires **Keep icons between launches**.
- Search and cache controls retain cached results during updates. Source grouping and name recovery preserve readable labels and distinguish different assets with the same display name. Cooked equipment types help categorize weapons, armor, and ammunition.
- Select individual items or groups and move them to the cart. **Send to player…** opens a separate quantity and recipient picker for one item while preserving the staged cart.
- **Cache enabled mods** runs a sequential queue with pause, resume, stop, and per-mod results. Installed mods and vanilla files can be read in the cache worker. Cache bundles preserve portable item taglines and tips.

### Mod achievements and Gamer Points

- Mods can declare achievements and award RuneSchema Gamer Points. In **Mods**, right-click an enrolled mod and choose **View Achievements**, or open **View All Achievements** to browse every enrolled mod.
- Achievement placards show the award's points and dim locked entries. Hover to see unlock details when available. The player profile shows the total with a color-tiered points badge.
- The native HUD plays a RuneSchema logo reveal for an unlock while the game keeps focus. The award can play an optional chime, and the notification respects Windows reduced-motion settings.

### Helpy responsiveness

- Input state updates and achievement requests use a background connection to RuneSchema Core. Closing Helpy coordinates with pending input work, and replies from a previous attachment cannot replace the active player's achievement view.
- Catalog responses reuse a shared snapshot so Helpy's transport can read a consistent catalog without copying the full result while the catalog lock is held.

### World map, HUD, and presentation

- The world atlas adds selectable zone close-ups, transport outlines, a coordinate view, and player centering. Scorned Wilderness has its own view. The map includes a named Dragon Gate destination for Rasthin’s Rest.
- Helpy adds optional startup artwork and progress, a coordinate HUD, and a HUD layout preview for minimap, coordinates, notifications, and loading artwork. HUD positions can be saved from the preview.
- Mods can use the shared HUD and presentation interfaces, declare input bindings, and supply an optional owner-only presentation handler for a registered consumable.

### Dedicated servers and multiplayer

- RuneSchema adds the CL260223 native dedicated-server filter binding. In an isolated Steam dedicated-server run, the server opened its game port, loaded the world, and requested native filter setup.
- The authority sends item-grant and access policy when the client connects and pushes policy changes to connected clients. A limit of **0** means no server total per grant request. Existing configured limits still apply.
- Hosts can configure world PIN access with separate self-delivery and self-teleport permissions, or save grants by character GUID. The server checks request identity, item IDs, quantity, and destination. Correlated results distinguish an accepted request from a completed action.
- **Mods → Server mods** shows the host’s enabled mods and versions beside local entries, including missing, disabled, version-different, and client-only entries. Authors can supply a download-page link through mod metadata.
- The bundled RSNetworking policy plugin adds opt-in actor policies and larger network payload budgets. The network bridge adds declared character-appearance snapshots and namespaced mod-data channels.
- The building registry checks compatibility before modded placement by comparing network ID fingerprints while retaining the verified native ID prefix.
- Item Delivery adds host-configured delivery lists with **Off**, **Deliver Once**, and **Always Deliver**. Its receipt logic binds deliveries to character identity and records completion on the matching save acknowledgement.

### Mods, authoring, and content registration

- Named `$RuntimeWidget` and `$RuntimeUI` rules filter events before walking the owner hierarchy. Wildcard rules and UI teardown retain their normal handling.
- Helpy's **Mods → UE4SS mods** list shows **J4S PAKLoader** and **Maxx's Mod Menu** badges on cards and in Compact view. Refresh the inventory after adding a descriptor.
- RuneSchema and UE4SS share a compact mod-management view with metadata, license inspection, next-launch loader controls, and cache actions. The UE4SS inventory distinguishes external packages and RuneSchema-owned packages.
- The bundled **RuneSchema.UE4SS.Bridge** lets an enabled standalone UE4SS mod declare and register RuneSchema content, including appearance and mod-data declarations.
- **Mods → Mod Menu 2** adds a key-gated Helpy editor with legacy callbacks, offline editing for supported settings, optional character tabs, and template import and export. Supported controls include sliders, radial choices, and RGB/RGBA colors. A schema error stays on its own page so valid pages remain available. The existing external Mod Menu keeps precedence when enabled.
- The runtime includes optional, key-gated Advanced Tooling. Helpy’s authoring tools build and update caches, and the repair tool verifies the matching package, backs up replacements, and preserves user mods, settings, saves, and caches.
- Cooked registry support expands to table extensions, skill declarations, world components, and guarded host console commands. Mods can declare local profiles, typed templates, and numeric providers. The settings processor handles up to 1,024 combined schema settings, tab keys, and template entries.
- Cooked world policies add hooks for building support, placement and dismantling, player phasing, material requirements, farming, resource yields, player effects, and enemy spawning. Material policy calls preserve native unlock, quantity, station, and authority checks.

### Saves, startup, and diagnostics

- RuneSchema reads and parses mod JSON ahead on a bounded worker pool when the host has at least four hardware threads. Loader callbacks and diagnostics still run in file order on the calling thread.
- Automatic reflection mapping capture now requires a fresh request from RuneSchema Core. Steam and Game Pass both reused their cached mappings on the next startup without writing a new dump.
- Helpy’s Save Recovery view lists character snapshots with their reason and active mod metadata. World snapshot and restore controls are opt-in. Cleanup stays scoped to the selected save and uses verified backups on supported paths.
- Character copy, import, and export follow redirected save roots. Core and Helpy share the resolved AppData root while guarding nested paths. Optional world archive errors are reported separately from verified cleanup backups.
- Startup discovery reuses mounted-directory results, ownership checks, and ready recipe references. Registry merging reduces duplicate copies. Recipe prefetch stays bounded, malformed plugin order entries leave other plugins available, and temporary reflected map and array values release nested allocations.
- The core and Helpy reduce repeated transport work, idle cache copies, registry notices, and diagnostic traffic. Helpy recovers its previous render target after a rejected resize and reports the window, graphics error, and source plugin where available.
- Diagnostics reset with each attached session and include resource sampling, startup timings, and bounded Lua and UE4SS activity reports. Helpy adds a persistent notification inbox, stable-release and hotfix notices, and a clipboard bug report.
- The runtime groups core plugins under `dlls/plugins` and the desktop app, HUD, and Helpy plugins under `Helpy`. The complete ZIP pairs the core, Helpy, cooked bridges, Lua adapters, and licenses from the same build.

## Verification

The J00003 Windows build passed its full native build, eight focused compression,
server-order, plugin/item and building contracts, eight client/server UE4SS import
audits, package/license/hash checks and strict documentation build. The final core
has no static Cabinet dependency. Steam, Game Pass and the modded Windows server
were installed with 66 runtime files hash-verified per target. Live Wine and
multiplayer acceptance remains a separate check. Third-party mod compatibility
is not certified by the framework's automated checks.

Vortex file: `RuneSchema-1.0.0.J00003-Vortex.zip`

SHA-256: `FDB2BBC4A78DDCB39CABC8C29357FAF84E340E65B1F9FFB5EA8FA2AE93279981`

Runtime source: `3b19973b8fd9f3fea11ee746d90e3513d4646064`.

## Feedback

[Report a bug on Nexus](https://www.nexusmods.com/runescapedragonwilds/mods/570?tab=bugs) with the build, platform, reproduction, and relevant diagnostic codes.


<!-- Historical section anchors retained during 1.0 promotion. -->
<span id="10-pre-release-in-development-candidate-100j00003"></span>
<span id="runeschema-10-pre-release-integration-changelog"></span>
