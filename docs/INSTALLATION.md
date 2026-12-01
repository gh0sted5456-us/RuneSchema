# Install or update RuneSchema

This guide covers a clean RuneSchema installation and the safest way to update
an existing setup. One unified RuneSchema mod format works across **Steam, Epic,
Xbox Game Pass, Dedicated Servers, and Linux/Proton** — only the UE4SS
installation path and stock UE4SS package differ by storefront.

New to RuneSchema? Start with [what RuneSchema is and how its files work](MOD-HOSTS-AND-GETTING-STARTED.md).
Installing with Vortex? See the [Vortex FOMOD guide](experimental/VORTEX-INSTALLATION.md).

## Before installation

You need:

- a working *RuneScape: Dragonwilds* installation;
- the matching stock UE4SS setup for your storefront (`Win64` for Steam/Epic/Server, `WinGDK` for Xbox Game Pass);
- a single complete `RuneSchema-<version>.zip` package from [Downloads & release channels](CURRENT-RELEASE.md);
- a backup of any character or world you care about before testing new mods.

Close Dragonwilds and exit Helpy completely before replacing RuneSchema, UE4SS,
or PAK files. There is one unified `RuneSchema-<version>.zip` per release
containing the core DLL, Helpy, registry/networking bridges, and licenses — no
separate Core or Universal choice is needed (older `e`/`m` suffixes are
historical).

## Install path by platform

=== "Windows · Steam / Epic / Server"

    Install inside your UE4SS `Mods` directory under `Win64`:

    ```text
    <GameRoot>/RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/
    ```

    Standard Steam, Epic, and Windows Dedicated Server installs all share the
    `Win64` binary directory.

=== "Windows · Xbox Game Pass (WinGDK)"

    Install inside your Game Pass UE4SS `Mods` directory under `WinGDK`:

    ```text
    <XboxGames>/RuneScape Dragonwilds/Content/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema/
    ```

    Game Pass builds require the WinGDK UE4SS signature/offset configuration in
    your UE4SS install. See [Platform & multiplayer compatibility](COMPATIBILITY.md)
    and [Vortex Game Pass setup](experimental/VORTEX-INSTALLATION.md).

=== "Linux / Steam Deck (Proton)"

    Install into the Proton Steam library's `Win64` UE4SS `Mods` folder using
    **uncompressed DLLs** (included automatically in current packages and the
    Vortex Linux/Proton option):

    ```text
    <SteamLibrary>/steamapps/common/RuneScape Dragonwilds/RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/
    ```

    See [Platforms, Wine & Proton](experimental/COMPATIBILITY.md) for Proton
    setup scripts and `dwmapi.dll` override instructions.

## Runtime folder layout

Current `0.9.0.7+` packages separate core plugins, Helpy plugins, and settings
cleanly (see [Runtime folders](RUNTIME-LAYOUT.md) for the full tree; legacy
`RuneSchema/plugins/` layouts remain supported as a fallback):

```text
ue4ss/
  Mods/
    mods.txt                    # must contain: RuneSchema : 1
    RuneSchema/
      dlls/
        main.dll                # RuneSchema Core
        plugins/                # core plugins (RegistryBridge, RSNetworking, RSSaves, ...)
      Helpy/
        Helpy.exe               # native overlay & desktop companion
        plugins/                # Helpy plugins (ModMenu2, Wiki, Achievements, ...)
      mods/
        runeschema.txt          # your enabled RuneSchema add-ons and load order
      scripts/                  # RuneSchema UE4SS Lua bootstrap
      settings/
        settings.ini            # framework settings (legacy settings.jsonc auto-migrates)
        plugins.txt             # enable/disable bundled plugins (1 = on, 0 = off)
        licenses/               # consolidated license notices
```

Do not move the contents of `RuneSchema/mods/` into the game's ordinary `Paks/`
folder, and never delete only one file from a `.pak` / `.utoc` / `.ucas`
triplet — disable the plugin or remove its entire folder instead.

## Enable RuneSchema itself

In UE4SS `Mods/mods.txt`, confirm RuneSchema is enabled:

```text
RuneSchema : 1
```

Use `0` only to disable RuneSchema completely on the next launch.

If a mod includes an optional `logicmods/` folder, RuneSchema's Lua helper
starts its cooked `ModActor` automatically without editing `BPModLoaderMod`
(`luaActorLoader = true` and `patchScript = false` in `[bpModLoader]` of
`settings/settings.ini`; see [Settings and AppData](SETTINGS-INI.md)). A mod's
`ue4ss/<Package>/Scripts/main.lua` companion needs no separate line in UE4SS
`mods.txt`. See [Blueprint and Lua companion folders](PSEUDO-LOADERS.md).

## Enable individual RuneSchema mods

RuneSchema reads its add-on load order from:

```text
RuneSchema/mods/runeschema.txt
```

List one mod folder per line:

```text
MyWeaponPack : 1
MyStationPack : 1
OldTestMod : 0
```

- `1` enables the folder; `0` disables it. If the same name appears more than
  once (regardless of letter case), the disabled line wins.
- Line order sets load order — keep base mods above patches that depend on them.
- Disabled entries are preserved if a folder is temporarily missing. Save the
  file as UTF-8.

## Opening Helpy

New installations default to Helpy's **native in-game overlay** toggled with
**F2**, while keeping the **standalone desktop window and system tray**
available at any time. Change the presentation mode, opacity, scale, or hotkey
in **Settings** or [`settings.ini`](SETTINGS-INI.md#helpy-shortcut). See
[Helpy desktop, overlay and settings](HELPY-STANDALONE.md).

## Check for updates in Helpy

Open **Settings → Updates & runtime** to compare your installed RuneSchema
version with GitHub `main` and the latest published release. Automatic checks
run at most once per day when Helpy opens and can be turned off for offline
setups.

Only public version metadata is requested — Helpy never sends character or world
data and never auto-installs updates. Results cache under
`%LOCALAPPDATA%\RSDragonwilds\RuneSchema\core\HELPY\updates.json`.

## UE4SS build identity and compatibility

Helpy reports the loaded UE4SS build in its runtime footer and **Updates &
runtime** panel by verifying the commit recorded in the loaded `UE4SS.dll`.

- **No upper build lock**: RuneSchema detects available capabilities and uses
  fallbacks for optional APIs rather than rejecting newer UE4SS builds by
  number. Future breaking ABI changes in UE4SS can still require a rebuilt
  RuneSchema. RuneSchema never replaces or modifies `UE4SS.dll`.
- **UE4SS v4.0.0+ floor for `0.9.0.9` experimental builds**: Experimental builds
  compiled against the UE4SS v4.0.0 SDK import native exports absent from UE4SS
  3.0.1, so UE4SS 3.0.1 cannot load `0.9.0.9` `main.dll`. Earlier `0.8.0.x` /
  `0.9.0.7` / `0.9.0.8` releases run on UE4SS 3.0.1+.

## Update an existing installation

1. Close Dragonwilds and choose **Exit Helpy** from the tray/window.
2. Back up your current `RuneSchema/` folder.
3. Preserve your `mods/` folders, `mods/runeschema.txt`, `settings/settings.ini`,
   and `settings/plugins.txt` (or legacy `plugins/plugins.txt`).
4. Replace the RuneSchema program files (`dlls/`, `Helpy/`, `scripts/`) from the
   same release package — never mix DLLs from two different versions.
5. Launch the game and wait at the main menu while initial setup finishes.
6. Check `UE4SS.log` for the RuneSchema startup summary, then test world entry,
   return to menu, and world re-entry.

See [Optional bridges](OPTIONAL-BRIDGES.md) before disabling a bridge plugin
that a content mod depends on.

## Confirm a successful start

`UE4SS.log` should show RuneSchema starting and completing its content-loading
phases, and both RuneSchema Core and Helpy should report the **exact version**
of the package you installed. If versions are mixed or older than expected,
check for a leftover DLL in the active UE4SS folder before troubleshooting a
mod.

Some optional features reporting unavailable is normal and not a failed start.
If a code appears in the log, look it up in the [Diagnostic Code Explorer](ERROR-CODES.md).

## Disable RuneSchema temporarily

Set `RuneSchema : 0` in UE4SS `Mods/mods.txt` and restart the game.

!!! warning "Save cleanup is inactive while RuneSchema is disabled"
    Disabling RuneSchema also disables its pre-load save protection. If a
    character still references removed mod content, restore that mod or
    re-enable RuneSchema before loading the character. See
    [Save safety](SAFE-SAVE-AND-LEDGER.md).
