---
channel: experimental
promote_to: VORTEX-INSTALLATION.md
---

!!! info "Experimental · 0.8.1.0"
    This guide describes the experimental branch. For the current public package, see
    [stable downloads](../CURRENT-RELEASE.md). [Experimental overview](index.md).

# RuneSchema and Vortex

Development builds produce one Vortex archive for Steam and Game Pass, on
Windows or Linux/Proton. It contains the framework and does not replace UE4SS.

1. Close Dragonwilds and stop its server before deployment.
2. Install the appropriate UE4SS 4.0 build separately (including the mandatory
   Game Pass `UE4SS_Signatures` folder if installing for Xbox Game Pass).
3. Install `RuneSchema-<version>-Vortex.zip` with Vortex 1.14 or newer.
4. Choose your operating system and edition in the FOMOD installer:
   - **Step 1 — Operating System:** choose **Windows** or **Linux (Steam / Proton / Steam Deck)**.
   - **Step 2 (Windows only) — Windows Edition:**
     - **Steam / Epic / Dedicated Server (Universal)** installs to
       `RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema` (universal `Win64`
       lane covering Steam client, Epic Games, and Windows Dedicated Server;
       does not require Game Pass `UE4SS_Signatures`).
     - **Xbox Game Pass (WinGDK)** installs to
       `RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema` inside your Xbox
       Game Pass `Content\` game root (`Content\RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema`)
       and adds `tools/gamepass/GAMEPASS-SIGNATURES.txt` and `Check-GamePassUE4SS.ps1`
       to verify your Game Pass UE4SS installation includes the mandatory
       `UE4SS_Signatures\StaticConstructObject.lua`.
   - **Step 3 (Linux only) — Linux / Proton Setup:** installs the same framework
     into Steam's `RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema` directory
     and adds `tools/proton` (`proton-setup.sh`, `use-ue4ss-dwmapi.sh`,
     `check-ue4ss-abi.py`, `README.txt`) covering both the game and Windows
     Dedicated Server under Proton. Choose **UE4SS 4.0 dwmapi.dll setup script
     (recommended)** (no launch option needed) or **Steam launch option**. Your
     choice is saved in `tools/proton/NEXT-STEP.txt`. Then follow
     [Steam on Linux and Steam Deck](COMPATIBILITY.md#steam-on-linux-and-steam-deck-proton).
   The archive's override file sets the game-root Engine Injector mod type, so the
   chosen path is relative to the game folder.
5. All DLLs are uncompressed, so the same files work on Windows and under Proton.
6. Deploy, then verify `main.dll` is under
   `RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/dlls` (Steam / Epic /
   Dedicated Server / Proton), or `Content/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema/dlls`
   on Game Pass. Enable `RuneSchema : 1` in UE4SS's `Mods/mods.txt`.

The installer does not detect your version of the game. If you picked the wrong
one, reinstall the mod in Vortex and choose again.

The only ordinary PAK-folder addition is
`RSDragonwilds/Content/Paks/~mods/RuneSchema-README.txt`. It explains where the
framework lives. It does not load content. Plugin containers stay together
inside `RuneSchema/plugins`.

Vortex's file overrides **do not apply to collection installations**. Collection
authors must verify their extension's mod type and destination mapping
separately. A live Vortex deployment and collection workflow have not yet been
certified. See the [official override documentation](https://github.com/Nexus-Mods/Vortex/wiki/File-Based-Override-Instructions).

## Incomplete RegistryBridge triplets

Current framework layout:

```text
RuneSchema/plugins/
  RuneSchema.RegistryBridge/paks/RegistryBridge/
    RegistryBridge_P.pak
    RegistryBridge_P.ucas
    RegistryBridge_P.utoc
  RSNetworking/paks/Networking/
    Networking_P.pak
    Networking_P.ucas
    Networking_P.utoc
```

Older installations may have a retired copy at `RSNetworking/paks/RegistryBridge`.
The development loader prefers the validated, enabled shared provider and
ignores that duplicate. If the shared provider is disabled or invalid, the
legacy copy must still be complete to load.

The reporter's generic `DID-NOT-START ... Incomplete pak/ucas/utoc triplet`
message did not record observed filenames, so the exact deployment fault is
unconfirmed. New validation compares stems without case sensitivity, ignores
metadata-only folders, and lists missing parts and observed container names.
A rejected optional plugin emits [RS-PLUG-009](../ERROR-CODES.md#rs-plug-009);
the core and independent plugins continue. Dependent content may be unavailable.

Ordinary NTFS hardlinks are supported. Payload symlink/reparse validation is
unchanged. Preserve settings and add-ons, repair staging, then redeploy the
complete plugin. Do not delete a random member of its triplet.

## Build the archives

The normal build adds `RuneSchema-<version>-Vortex.zip`. It replaces the
earlier separate Steam and Game Pass archives. For an existing clean payload:

```powershell
./build/package-vortex.ps1 -RuneSchemaRoot ./dist/clean/RuneSchema `
  -OutputPath ./dist/RuneSchema-Vortex.zip -Version 0.9.0.9
```

The archive holds a FOMOD (`fomod/ModuleConfig.xml`) that asks for the operating
system (**Windows** or **Linux**), then either the Windows edition (**Steam /
Epic / Dedicated Server (Universal)** or **Xbox Game Pass (WinGDK)**) or how
Proton should load UE4SS 4.0's `dwmapi.dll`, plus an override file that only
sets the mod type. Vortex merges the two and applies the mod type after the
FOMOD runs. The Linux choice adds `source/proton` (`proton-setup.sh`,
`use-ue4ss-dwmapi.sh`, `README.txt`) and `build/check-ue4ss-abi.py` as
`tools/proton`; the Game Pass choice adds `source/gamepass`
(`GAMEPASS-SIGNATURES.txt`, `Check-GamePassUE4SS.ps1`) as `tools/gamepass`.
Neither replaces any framework file. The packager refuses UPX-packed DLLs,
runtime/user data, nonempty mod folders, reparse entries and incomplete
containers. It leaves the input intact.
The standalone Helpy executable remains an optional separate artifact.
