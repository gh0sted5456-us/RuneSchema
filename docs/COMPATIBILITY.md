# Platform and multiplayer support

## Linux hosting, Wine and Proton

J00003 replaces Cabinet/XPRESS welcome encoding with bundled miniz/zlib (`runeschema-ids-v2:`)
on both Windows and Wine. Server-order negotiation, payload limits, native-prefix checks,
identity proofs and ownership checks remain enabled. Update server and clients together:
older clients do not understand v2. Windows J00003 clients can still read legacy v1
welcomes. Wine clients refuse legacy XPRESS welcomes with a server-update error before
calling a Cabinet stub. The portable codec and malformed/capacity fixtures pass on Windows;
a real Wine client/server acceptance test remains required.


!!! warning "Compatibility investigation — not yet verified on Linux"
    The J00003 runtime is built and tested on Windows. It has not passed a real
    Wine/Proton client or hosted-server test. Do not interpret the presence of
    Windows DLLs or Helpy.exe as native Linux server support.

Jagex supplies both Windows and Linux dedicated servers. Its official container
launches a Linux server script. Stock UE4SS currently documents native Linux
builds as unsupported ([Jagex hosting guide](https://runescapedragonwilds.help.jagex.com/hc/en-gb/articles/45365343055249-Dedicated-Servers-How-to-Guide),
[official container](https://github.com/runescape/rsdw-dedicated),
[UE4SS build support](https://docs.ue4ss.com/)).

A Windows x64 Dragonwilds server running inside Wine is the relevant path for
the existing RuneSchema DLLs. A native Linux executable cannot load these PE DLLs
as a normal UE4SS mod. It would require a compatible native loader, Linux builds
of RuneSchema and its native plugins, and platform-specific game bindings.
Before deploying on Shockbyte, confirm whether its service runs **Binaries/Win64**
through Wine or **Binaries/Linux**, and whether the provider permits choosing the
Windows server executable and supplying the UE4SS proxy override.

Users have reported loading UE4SS and RuneSchema 0.8.0.1 on their hosts. That is a
useful baseline for the same Windows-under-Wine configuration, rather than proof
that the newest renderer, bridge and host setup are equivalent. Compared with
0.8.0.1's in-process Direct3D 11 UI, the current game-side bridge delay-loads its
optional graphics libraries and leaves the desktop renderer/SDL in Helpy.exe.
An import-contract test prevents the bridge from acquiring those eager UI
dependencies; noninteractive window stations do not auto-launch the GUI.

For a Wine test, keep the game, UE4SS, RuneSchema DLLs and Helpy in the **same Wine
prefix and user session**. Helpy's bridge uses Windows-local IPC; a separately
started prefix is not a remote client. Client AppData caches live inside that prefix. Dedicated servers use [profile-local storage](servers/dedicated-setup.md#dedicated-server-profile-paths).
The UE4SS proxy must load as native: its maintainers describe
`WINEDLLOVERRIDES="dwmapi.dll=n,b"` for the dwmapi proxy. Match the override to the
proxy actually supplied by your UE4SS package; do not rename RuneSchema's DLLs
([UE4SS maintainer guidance](https://github.com/UE4SS-RE/RE-UE4SS/issues/1189)).

Helpy is a graphical application. Its desktop window needs a working display and
Direct3D 11 translation; its exclusive-fullscreen overlay additionally needs
verified cross-process GPU sharing and input capture. The desktop renderer has
a composition fallback, but successful desktop rendering does not prove native
overlay support. A headless hosted server should not require Helpy's graphical
window to register content. The optional cache authoring worker also needs Windows
PowerShell and the Windows .NET SDK; Wine alone does not install these prerequisites.

The required test is a disposable Windows server under Wine: confirm UE4SS and
all RuneSchema native plugins load, registration matches, a Windows client joins,
item delivery/teleport requests complete, and shutdown releases the bridge. Test
Helpy cache browsing separately with no game, then connection and reconnect in the
same prefix. Record Wine/Proton, UE4SS, game and graphics-driver versions with logs.
Provider file upload access alone does not establish permission to run this setup.

### Steam on Linux and Steam Deck (Proton)

<a id="0810-wine-compatibility-packaging"></a>
RuneSchema ships one package for Windows and Proton. Every DLL is uncompressed:
there's no UPX packing, so Wine loads RuneSchema's DLLs and resolves their imports
like Windows does. The build refuses a UPX-packed DLL.

Proton has its own `dwmapi.dll` and uses it instead of UE4SS's unless told
otherwise, so UE4SS never starts. You can fix that with the setup script or a
Steam launch option.

1. Install UE4SS 4.0 (with `dwmapi.dll`) into `RSDragonwilds/Binaries/Win64` as usual.
2. Install RuneSchema. In Vortex, choose **Player → Steam → Linux / Proton**,
   or **Server → Linux** for a Windows dedicated server already configured
   under Proton/Wine. For manual installation, copy the complete `RuneSchema`
   folder into `RSDragonwilds/Binaries/Win64/ue4ss/Mods`.
   UE4SS and its Proton configuration are separate prerequisites. The optional
   scripts described below are available in the repository's `source/proton`
   directory; copy them separately into `RuneSchema/tools/proton` if using
   those helpers. They are not bundled in the framework installer.
3. Start Dragonwilds (or the Dedicated Server) once with Proton and close it, so
   its Proton prefix exists.
4. Do one of these:
   - **UE4SS 4.0 `dwmapi.dll` setup script (recommended).** From the game or
     dedicated server folder, run:

     ```text
     sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh --fix
     ```

     Or to configure ONLY the UE4SS 4.0 `dwmapi.dll` override (supports
     `--check`, `--apply`, `--revert`, `--prefix <path>`):

     ```text
     sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/use-ue4ss-dwmapi.sh --apply
     ```

     It enables `RuneSchema : 1` in UE4SS's `mods.txt` (preserving existing
     mods) and adds a per-executable DLL override (`"dwmapi"="native,builtin"`)
     to the Proton prefix's `user.reg` under
     `Software\Wine\AppDefaults\<exe>\DllOverrides` for every `*-Shipping.exe`
     in `Binaries/Win64` (both `RSDragonwilds-Win64-Shipping.exe` and
     `RSDragonwildsServer-Win64-Shipping.exe`). It discovers prefixes across
     standard Steam, Steam Deck SD cards, and Flatpak Steam (or accepts
     `--prefix <path>`). Every file it modifies is backed up once as
     `*.before-runeschema` and edited in place so later changes are never lost.
     No launch option is needed. If a Proton update ever resets `user.reg`, run
     the script again.
   - **Steam launch option.** Set **Steam > Dragonwilds (or Dedicated Server) >
     Properties > General > Launch Options** to
     `WINEDLLOVERRIDES="dwmapi=n,b" %command%`. Then run the script with
     `--fix --no-prefix`, which only enables RuneSchema in `mods.txt`.

Without options, `proton-setup.sh` only reads files. It finds UE4SS 4.0's
`dwmapi.dll` and `UE4SS.dll` (warning on conflicting legacy proxies), scans
every RuneSchema/plugin DLL to verify none are UPX-packed, and runs
`check-ue4ss-abi.py` when `python3` is installed.

Helpy.exe runs inside the same Proton prefix as the game without requiring
Windows Explorer COM desktop launch, skips DirectComposition/WinRT capture
under Wine/Proton, keeps the native Linux/SteamOS window frame, and strips
proxy DLL overrides from `WINEDLLOVERRIDES` when launched so UE4SS never
injects into Helpy. Save Sync's Bluetooth link isn't available under Wine;
Wi-Fi sync still works (including on IPv6-disabled hosts).

The export checker reads both DLLs without loading them. Missing exports mean that
UE4SS build can't load this RuneSchema core. Matching exports don't prove C++
layout compatibility or gameplay support.

**Not yet verified on Linux.** The package, the FOMOD choice and the setup script
are tested on Windows against a mock game folder. A real Proton or Steam Deck run
is still needed. When you report a problem, add `PROTON_LOG=1` before `%command%`
and include `~/steam-<appid>.log`, UE4SS.log, RuneSchema's log and your Proton
version.

### Core DLL fails with `0x45A`

`0x45A` is Windows error 1114, `ERROR_DLL_INIT_FAILED`. It does not identify the
failing dependency or initializer. A fresh UE4SS log showing this while loading
`RuneSchema/dlls/main.dll` establishes a loader failure, not a registry or world
cleanup failure ([Microsoft error reference](https://learn.microsoft.com/en-us/windows/win32/debug/system-error-codes--1000-1299-)).

Packages up to 0.9.0.9 shipped UPX-packed DLLs; current packages don't. The
official 0.8.0.3 core DLL is UPX-packed and passes UPX's integrity test. A
controlled Windows fixture reproduced error 127 for an unpacked DLL with a
missing dependency export, but error 1114 when UPX deferred that same missing
export into its loader. UPX's loader returns failure if `GetProcAddress` cannot
resolve such an import
([upstream loader](https://github.com/upx/upx/blob/devel/src/stub/src/amd64-win64.pe.S)).
This explains why an import mismatch can appear as `0x45A`; it does not prove
the cause of a particular Proton report or establish that compression is broken.

Compared with the official 0.8.0.1 core, 0.8.0.3 adds seven UE4SS imports, including
`UFunction::GetFuncPtr`, `FWeakObjectProperty::StaticClass`, `Lua::execute_string`,
FURL construction/destruction and `RegisterLoadMapPreCallback`. The loaded host
must export the exact imported APIs. "Latest UE4SS" alone is insufficient to
compare two installations.

At startup, RuneSchema logs an older or newer UE4SS build when the loaded host's
version or a known commit establishes the order. It reports other same-version
revisions without guessing which came first. Version notices are advisory;
features still depend on the native capabilities and exports they require.

Record the exact Proton version and the UE4SS version/commit from its fresh
startup banner. Enable `PROTON_LOG=1` using
[Proton's runtime options](https://github.com/ValveSoftware/Proton#runtime-config-options)
and keep the existing proxy override. A controlled unpacked copy of the **same**
RuneSchema version can expose a named missing import or isolate a packed-loader
interaction. Such a diagnostic copy is not a complete runtime package or a
confirmed fix. Preserve the installed DLL outside the mod directory and restore
it after the test. Avoid introducing extra `mods`/`Mods` symlinks while isolating
the loader failure; use the directory actually configured by UE4SS.

RuneSchema uses one mod format for Steam, Epic, and Game Pass. You can use the same JSON definitions across stores. The game program is different between
store versions, so the correct RuneSchema and UE4SS package still matters.

## Character saves

The useful character information is the same kind of game data on each store,
but the stores keep it in different places. Steam and Epic use normal local save
files. Game Pass uses the Xbox save container.

RuneSchema does not move files between stores and does not directly rewrite an
Xbox container. It checks the character information while the game is loading
it, then lets the game and the store save normally.

## Multiplayer

Every player should use the same gameplay-changing mod set when a mod adds:

- items or equipment;
- recipes or stations;
- quests, dialogue, or events;
- enemies, drops, or vendors;
- magic or equipment behavior.

Visual-only changes may not be needed by a dedicated server, but every client
that must display a new mesh, icon, material, sound, or interface element needs
the matching PAK content.

The host or server decides gameplay results. Clients still need matching item
and recipe information so those results can be shown and used correctly.

On verified executable builds, the server advertises its registry order before
world entry and clients align matching local definitions to that order. Client-only
entries remain after the authority's entries. Existing native IDs are protected;
missing assets are not downloaded or invented. Update both the server and clients
together. `RUNESCHEMA_NETWORK_ID_SYNC=0` explicitly disables pre-join alignment;
unrecognized executable layouts still refuse native hook installation.

Building IDs have their own exchange during joining. RuneSchema includes them
in the first server announcement and retries the client acknowledgment up to
16 times, two seconds apart, while the owned player connection becomes ready.
After those initial attempts, unresolved exchanges continue once every ten
seconds while the connection remains active. Retries stop after a matching
reply and do not repeatedly reload quest or world snapshots. A temporary `BUILDINGS-PENDING` message means this exchange
is still finishing; it does not establish that your mod lists differ. The
`BUILDINGS-READY` message confirms the exchange completed. Each placement
still checks the selected ID against both building lists; an actual mismatch
remains blocked with `RS-NET-003`.

## Game updates

A game update can move content, rename fields, or change how a feature starts.
After an update:

1. keep important characters backed up;
2. confirm that RuneSchema supports the new game build;
3. test with a small mod set first;
4. read the log for unavailable features or missing content paths;
5. test both first entry and re-entry before continuing normal play.

## UE4SS scheduling and API audit

Included in the complete 2026-11-06 candidate; use matching Core, Helpy and Lua files.

- The optional ModActor loader schedules its initial world check with
  `ExecuteInGameThreadWithDelay(0, ...)`. If the host lacks delayed actions or
  rejects scheduling, it reports that initial check as deferred and retains
  its load-map hooks. It does not fall back to an async timer.
- Relay, mapping, HUD and Mod Menu helpers already use game-thread delayed
  actions. RuneSchema's shipped Lua helpers do not call `ExecuteWithDelay`,
  `ExecuteAsync` or `LoopAsync`.
- The Core implements the current single-hook-pointer `on_lua_start` callback.
  Its deprecated vector overload is deliberately retained for older supported
  hosts that invoke only that callback. Removing it would break their package
  discovery; installation remains idempotent if a host invokes both.
- The audit found explicit `FNAME_Find`/`FNAME_Add` choices and `.Get()` access
  in the inspected lookup/object-pointer paths; no SDK upgrade is bundled.
  Unreal's `IncludeDeprecated` property flag is intentional reflection behavior,
  not a deprecated UE4SS API.

These changes follow UE4SS's [delayed-action API](https://docs.ue4ss.com/dev/lua-api/global-functions/delayedactions.html),
[callback overloads](https://github.com/UE4SS-RE/RE-UE4SS/blob/main/UE4SS/include/Mod/CppUserModBase.hpp)
and [upgrade guide](https://github.com/UE4SS-RE/RE-UE4SS/blob/main/docs/upgrade-guide.md).
Scheduler tests cover missing/failed scheduling, deferred execution and map-load
fallback. These checks do not replace live Steam/Game Pass or Lua-restart tests.


<!-- Historical section anchors retained during 1.0 promotion. -->
<span id="multiplayer-co-op"></span>


## Game Pass PC Direct Connect

**Available in 1.0.1.** This restores the game's existing
**Play → Online → Direct** tab in the Windows Game Pass client. It does not
apply to an Xbox console, Steam/Epic, or a dedicated-server process.

The detected runtime source lane is checked **before** signature resolution or
hook registration. Only the Game Pass client lane can register the native gate
and menu observer; Steam/Epic, dedicated-server and unknown lanes return without
registering either. A matching byte signature alone cannot activate this fix in
another lane, even when the same RuneSchema package is installed there.

The current Game Pass build contains the Direct panel but collapses its tab
and explicitly rejects that tab in the native switcher. RuneSchema restores
the tab container after menu initialization and narrowly adjusts that rejection.
The native IP/port, password, world-type, character-selection and join flow
continue to run. Account sign-in, multiplayer privileges, content restrictions,
crossplay and server authentication remain game-owned.

Enter the server's address in the native Direct panel, select the appropriate
world type, and join using a compatible character. An open tab does not prove
that the destination is reachable or that the server accepts this client.

The native function must uniquely match an executable unwind entry, and its
online-check/Direct-tab branch context must match the inspected build. If it
does not, the hook stays inactive and reports `[DIRECT-CONNECT][INACTIVE]`.
`[DIRECT-CONNECT][READY]` reports that the native tab was restored; it is not a
successful connection receipt. Keep the original UE4SS host and storefront setup.

Regression checks cover client/server lane isolation, all byte-sized tab values,
preservation of other CPU flags, changed/truncated native code, and the captured
Game Pass function. Live connection acceptance is recorded separately from these
checks.

## Native registry welcome compatibility

RuneSchema 1.0.2 recognizes Steam CL-269512, dedicated-server CL-269512 and Game Pass 101.2, along with earlier verified profiles.

These updates moved the native welcome call site and changed executable fingerprints. RuneSchema recognizes the current profiles and checks their exact bytes before installing the welcome hook. Each profile belongs to its Steam, Game Pass or dedicated-server source lane. A different lane cannot select it.

For an unknown fingerprint, startup can discover a relocated, unchanged call contract. It searches readable executable sections for the selected lane's exact byte sequence, requires exactly one occurrence and validates its containing runtime-function range and unwind metadata. Image bounds, section overlaps, unreadable memory, duplicate signatures and malformed exception metadata stop discovery. A known profile with changed bytes fails validation rather than escaping into discovery.

Discovery returns the verified virtual-call slot, never the interior signature address as a function entry. It runs once at startup. This protects against compatible relocation. Exact local bytes cannot prove that every surrounding semantic ABI remains compatible after a game update. Changed contracts still require a disassembly audit and a new verified profile.

The server supplies registry order before entry. A client only applies the order when the welcome identifies the same RuneSchema release. A missing or different build leaves the local order unchanged and keeps native entry available. Update both sides together. A content warning about an individual mod version does not establish whether any IDs moved.

Check `RuneSchema.log` for `[NETWORK-ID-SYNC][PLAN]`. The `moved` count lists slots that would change, including planned building slots. A zero means the client needs no reorder. `[MATCH]` or `[SYNCHRONIZED]` follows verification. The client checks the live registry classes, exact asset paths, persistence IDs, protected prefixes and client-only rows against the plan. A failed post-alignment check triggers rollback and stops that join before map load.

Clients retain client-only entries while aligning shared IDs. Existing manifest, ordering and operation-specific checks remain active. Registry synchronization leaves save cleanup and mod activation to their existing policies.

With advanced logging enabled, `[NETWORK-ID-SYNC][WELCOME-DISCOVERY]` identifies an unknown fingerprint resolved through discovery, including its lane, call-site RVA, containing function and slot. `[NETWORK-ID-SYNC][READY]` confirms startup validation and callback registration. `[HOOK]` confirms an authority-world hook installation. `[OFFER]`, `[MATCH]` or `[SYNCHRONIZED]` confirm subsequent negotiation. Startup readiness alone is not a completed client/server join test.

### Dedicated server traffic

Dedicated servers continue to answer registry, building and mod-data requests. They skip local dialog discovery, client receipt processing and local handshake attempts. Helpy still gets the server mod list. Multiplayer policy refresh waits for an authority world, and teardown clears the departing actor's request state. Only player teardown scans relay peers and appearance records.

Uploads and subscription or resync requests have separate limits of 16 requests per second per player for each group. The relay still enforces its per-peer byte and packet limits. A subscription no longer uses an upload slot. Other request limits, server authorization and item ID checks are unchanged.

The server drains up to 16 packets per interval, with up to four for one recipient. During a bulk transfer it checks the first 16 queued deliveries for that recipient and can send one single-packet message from another channel after the first bulk chunk and every four bulk chunks thereafter. Messages stay in order within each channel. Mods that depend on ordering between separate channels should wait for confirmation before sending the dependent action.

### Reading a slow server session

Look for `[PERF]` in `RuneSchema.log`. These summaries work with advanced logging off. All times are wall-clock measurements. Nested timings overlap.

- `[REGISTRY][PROBES]` separates the time spent on unsuccessful native lookups from processing successful roots. `complete=false` keeps native fallback discovery available. Use `[DECLARATIONS]` for inventory and metadata timings and `[RECIPES]` for reference, property and placement costs.
- `[IDENTITY]` separates the live data audit, building snapshot and owner/version lookup. `[WELCOME]` times native handling, the complete snapshot, encoding plus order proof and publication. A cache hit still checks live IDs. A new game mode or a changed manifest requires a new offer.
- On a dedicated server, `[BRIDGE]` covers at least ten seconds. It reports gaps of 250 ms or more, busy callbacks and relay activity. Quiet windows are omitted. Full timing reports stay in `RuneSchema.log`, including when advanced logging is enabled. If a gap reaches one second, UE4SS shows a short notice with the longest gap in that window. `peak_gap_us` measures time between engine callbacks, including pauses. `tick_peak_us` measures the bridge's deferred work. Request time can overlap tick time. Relay queue bytes and sends cover RuneSchema mod data only.

Compare the first join with a reconnect in the same world. If frame gaps remain large while bridge times stay small, capture a server game-thread profile alongside the native game log. These counters cannot establish packet loss or round-trip time.
