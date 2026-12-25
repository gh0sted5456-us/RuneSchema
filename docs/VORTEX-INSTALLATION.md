# RuneSchema and Vortex

RuneSchema 1.0.7 ships three Vortex FOMOD archives for Steam, Game Pass, and
Dedicated Servers on Windows or Linux/Proton:

- **`RuneSchema-1.0.7-Vortex.zip`** (Combined: RuneSchema Core + Helpy)
- **`RuneSchema-Core-1.0.7-Vortex.zip`** (Core runtime only, without Helpy)
- **`RuneSchema-Helpy-1.0.7-Vortex.zip`** (Helpy add-on to install on top of RuneSchema Core)

None of the RuneSchema archives replace UE4SS.

1. Close Dragonwilds and stop its server before deployment.
2. Install the appropriate UE4SS 4.0 build separately (including the mandatory
   Game Pass `UE4SS_Signatures` folder if installing for Xbox Game Pass).
3. Install `RuneSchema-<version>-Vortex.zip` with Vortex 1.14 or newer.
4. Choose **Player or Server** in the FOMOD installer:
   - **Player:** choose **Steam** or **Game Pass**. Steam then asks for
     **Windows** or **Linux / Proton**. Game Pass uses Windows and goes
     straight to installation.
   - **Server:** choose **Windows** or **Linux**. Linux requires the Windows
     dedicated server and UE4SS already working through Proton/Wine.
   Steam and server choices install to
   `RSDragonwilds\Binaries\Win64\ue4ss\Mods\RuneSchema`. Game Pass installs to
   `RSDragonwilds\Binaries\WinGDK\ue4ss\Mods\RuneSchema` inside its `Content`
   game root. UE4SS signatures, loaders and Proton/Wine setup stay separate
   from this framework package. For Proton prerequisites, see
   [Steam on Linux and Steam Deck](COMPATIBILITY.md#steam-on-linux-and-steam-deck-proton).
   The J00004 override selects **Root Folder** (`runescapedragonwilds-root`) in
   ChemBoy1's Dragonwilds extension v1.3.2 (Nexus extension 1273). Its `dinput`
   compatibility is disabled; earlier packages using that type could deploy under
   `Paks/~mods`. If an existing installation still shows **Default**, change its
   type to **Root Folder** before redeploying. The chosen paths are relative to
   the Steam game root or Game Pass `Content` folder.
5. All DLLs are uncompressed, so the same files work on Windows and under Proton.
6. Deploy, then verify `main.dll` is under
   `RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/dlls` (Steam / Epic /
   Dedicated Server / Proton), or `Content/RSDragonwilds/Binaries/WinGDK/ue4ss/Mods/RuneSchema/dlls`
   on Game Pass. Enable `RuneSchema : 1` in UE4SS's `Mods/mods.txt`.

The installer does not detect your version of the game. If you picked the wrong
one, reinstall the mod in Vortex and choose again.

The ordinary PAK-folder additions are the empty
`RSDragonwilds/Content/Paks/~mods/.keep` marker and `RuneSchema-README.txt` beside
it. They create and explain the folder; they do not select a Vortex mod type or
load content. Plugin containers stay together
inside `RuneSchema/dlls/plugins`.

The extension IDs and routing were checked against its [v1.3.2 source](https://github.com/ChemGuy1611/ChemBoy1-Vortex-Games/blob/main/game-runescapedragonwilds/index.js).

## Manual installation

The Steam and Game Pass manual ZIPs each contain the complete `RuneSchema`
folder. Copy that folder into the existing `ue4ss/Mods` folder for your platform,
using the paths above. The runtime files are identical and select the native
platform lane when loaded. Keep local settings, activation keys, saves and
add-on mods when upgrading. Enable `RuneSchema : 1` in UE4SS's `Mods/mods.txt`
while preserving its other entries. UE4SS must already work for your platform.

Vortex's file overrides **do not apply to collection installations**. Collection
authors must verify their extension's mod type and destination mapping
separately. A live Vortex deployment and collection workflow have not yet been
certified. See the [official override documentation](https://github.com/Nexus-Mods/Vortex/wiki/File-Based-Override-Instructions).

## Incomplete RegistryBridge triplets

Current framework layout:

```text
RuneSchema/dlls/plugins/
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
A rejected optional plugin emits [RS-PLUG-009](ERROR-CODES.md#rs-plug-009);
the core and independent plugins continue. Dependent content may be unavailable.

Ordinary NTFS hardlinks are supported. Payload symlink/reparse validation is
unchanged. Preserve settings and add-ons, repair staging, then redeploy the
complete plugin. Do not delete a random member of its triplet.

## Build the archives

The normal build adds `RuneSchema-<version>-Vortex.zip`. It replaces the
earlier separate Steam and Game Pass archives. For an existing clean payload:

```powershell
./build/package-vortex.ps1 -RuneSchemaRoot ./dist/clean/RuneSchema `
  -OutputPath ./dist/RuneSchema-Vortex.zip -Version 1.0.0.J00001
```

The archive holds a FOMOD (`fomod/ModuleConfig.xml`) with the Player/Server
flow above, plus an override file that only sets the mod type. Vortex merges
the two and applies the mod type after the FOMOD runs. Every route installs
the same complete framework folder. The packager refuses UPX-packed DLLs,
runtime/user data, nonempty mod folders, reparse entries and incomplete
containers. It leaves the input intact.
The standalone Helpy executable remains an optional separate artifact.
