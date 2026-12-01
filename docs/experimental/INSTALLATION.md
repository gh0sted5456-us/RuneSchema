---
channel: experimental
promote_to: INSTALLATION.md
---

!!! info "RuneSchema 1.0 Pre-release — UE4SS v4.0.0+ required"
    This guide describes the **1.0 pre-release** (`experimental` branch). Builds
    on this channel require **UE4SS v4.0.0 or newer** (UE4SS 3.0.1 cannot load
    `main.dll`). For the `0.9` main channel, see
    [Downloads & release channels](../CURRENT-RELEASE.md) and the
    [1.0 Pre-release overview](index.md).

# Install or update RuneSchema (1.0 Pre-release)

This guide covers installing or updating the **1.0 pre-release** package. One
unified RuneSchema format and release archive works across **Steam, Epic, Xbox
Game Pass (WinGDK), Dedicated Servers, and Linux/Proton** — only the stock
UE4SS installation path differs by platform.

- Using Vortex? See the [Vortex FOMOD guide](VORTEX-INSTALLATION.md) (Windows
  Steam/Epic/Server, Xbox Game Pass WinGDK, and Linux/Proton).
- Running on Linux / Steam Deck? See [Platforms, Wine & Proton](COMPATIBILITY.md).
- New to the framework? Read [What RuneSchema is and how its files work](../MOD-HOSTS-AND-GETTING-STARTED.md).

## Before installation

You need:

- a working *RuneScape: Dragonwilds* installation;
- **UE4SS v4.0.0 or newer** configured for your storefront (`Win64` for Steam/Epic/Server, `WinGDK` with Game Pass signatures for Xbox Game Pass);
- a complete `1.0` pre-release standard or Vortex archive (see [Pre-release & pending changelog](PRE-RELEASE.md));
- a backup of any character or world used for testing.

Close Dragonwilds and choose **Exit Helpy** before replacing RuneSchema, UE4SS,
or PAK files. Keep `RuneSchema Core`, `Helpy.exe`, and all bundled plugins
from the **same** package — never mix DLLs from different versions.

## Install path by platform

=== "Windows · Steam / Epic / Server"

    ```text
    <GameRoot>/RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/
    ```

=== "Windows · Xbox Game Pass (WinGDK)"

    ```text
    <XboxGames>/RuneScape Dragonwilds/Content/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema/
    ```

    Game Pass installs require the WinGDK UE4SS signature/offset files inside
    your `WinGDK/ue4ss/` directory. Run the included `Check-GamePassUE4SS.ps1`
    helper (bundled in the Game Pass FOMOD option) to verify your UE4SS layout.

=== "Linux / Steam Deck (Proton)"

    ```text
    <SteamLibrary>/steamapps/common/RuneScape Dragonwilds/RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/
    ```

    All `1.0` pre-release DLLs (including Helpy and bundled plugins) ship
    uncompressed for Wine/Proton compatibility. See `proton-setup.sh` and
    `use-ue4ss-dwmapi.sh` in [Platforms, Wine & Proton](COMPATIBILITY.md).

## Runtime folder layout

The `1.0` pre-release uses the split runtime layout (see
[Runtime folders](../RUNTIME-LAYOUT.md); legacy `RuneSchema/plugins/` layouts
remain supported as fallback):

```text
ue4ss/
  Mods/
    mods.txt                    # must contain: RuneSchema : 1
    RuneSchema/
      dlls/
        main.dll                # RuneSchema Core
        plugins/                # core plugins (RegistryBridge, RSNetworking, RSSaves, ...)
      Helpy/
        Helpy.exe               # native in-game overlay & desktop companion
        plugins/                # Helpy UI plugins (ModMenu2, Wiki, Achievements, ...)
      mods/
        runeschema.txt          # enabled RuneSchema add-ons and load order
      scripts/                  # RuneSchema UE4SS Lua bootstrap
      settings/
        settings.ini            # framework settings (legacy settings.jsonc auto-migrates)
        plugins.txt             # enable/disable bundled plugins (1 = on, 0 = off)
        licenses/               # consolidated license notices
```

Do not move `RuneSchema/mods/` into the game's `Paks/` directory, and never
delete only one file from a `.pak` / `.utoc` / `.ucas` triplet.

## Enable RuneSchema & your mods

1. Confirm UE4SS `Mods/mods.txt` contains:

    ```text
    RuneSchema : 1
    ```

2. List your add-on folders in `RuneSchema/mods/runeschema.txt` (UTF-8, one per line):

    ```text
    MyWeaponPack : 1
    MyStationPack : 1
    OldTestMod : 0
    ```

   `1` enables a folder; `0` disables it (and overrides duplicate lines regardless
   of case). Line order controls load order — keep base mods above patches.

If a mod uses `logicmods/`, RuneSchema's Lua helper starts its cooked
`ModActor` automatically (`luaActorLoader = true` and `patchScript = false` in
`[bpModLoader]` of `settings/settings.ini`; see
[Settings and AppData](../SETTINGS-INI.md) and
[Blueprint & Lua companions](../PSEUDO-LOADERS.md)).

## Opening Helpy

New installations default to Helpy's **native in-game overlay** (**F2**), with
the **desktop window and system tray** also available at any time. Adjust
presentation mode, opacity, scale, and hotkeys in **Settings** or
[`settings.ini`](../SETTINGS-INI.md#helpy-shortcut). See
[Helpy desktop, overlay and settings](../HELPY-STANDALONE.md) and
[Native overlay](NATIVE-OVERLAY.md).

## Check for updates in Helpy

Open **Settings → Updates & runtime** to compare your installed build with
GitHub `main` and the latest published release. Checks run at most once per day
and can be disabled for offline setups. Only public version metadata is fetched
and cached under `%LOCALAPPDATA%\RSDragonwilds\RuneSchema\core\HELPY\updates.json`.

## UE4SS build identity and compatibility {#ue4ss-build-identity-and-compatibility}

Helpy shows the loaded UE4SS build in its footer and **Updates & runtime**
panel by verifying the commit recorded in the loaded `UE4SS.dll`.

- **UE4SS v4.0.0+ required for `1.0` pre-release**: Builds compiled against the
  UE4SS v4.0.0 SDK import native exports that UE4SS 3.0.1 does not provide, so
  a 3.0.1 host cannot load `main.dll` and RuneSchema will not log a startup
  summary.
- **No upper build lock**: RuneSchema checks capabilities at runtime and uses
  fallbacks for optional APIs rather than locking to one exact UE4SS build
  number. RuneSchema never replaces or modifies `UE4SS.dll`.

## Update an existing installation

1. Close Dragonwilds and choose **Exit Helpy**.
2. Back up your existing `RuneSchema/` folder.
3. Preserve your `mods/` folders, `mods/runeschema.txt`, `settings/settings.ini`,
   and `settings/plugins.txt` (or legacy `plugins/plugins.txt`).
4. Replace `dlls/`, `Helpy/`, and `scripts/` from the matching `1.0`
   pre-release package — never mix program files from two versions.
5. Start the game and wait at the main menu while startup completes.
6. Inspect `UE4SS.log` for the RuneSchema startup summary, then verify world
   entry, menu return, and world re-entry.

## Confirm a successful start

Verify in `UE4SS.log` and Helpy's footer that both **RuneSchema Core** and
**Helpy** report the **exact matching version** of the package you installed.
If a warning or error code appears, look it up in the
[Diagnostic Code Explorer](../ERROR-CODES.md).

## Disable RuneSchema temporarily

Set `RuneSchema : 0` in UE4SS `Mods/mods.txt` and restart the game.

!!! warning "Save protection is inactive while disabled"
    Disabling RuneSchema turns off its pre-load save cleanup and bundled
    RSSaves integration. Restore removed mod content or re-enable RuneSchema
    before loading characters that depend on removed mods. See
    [Save safety](../SAFE-SAVE-AND-LEDGER.md).
