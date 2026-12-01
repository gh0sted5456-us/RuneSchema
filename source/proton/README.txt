RuneSchema on Linux and Steam Deck (Proton — Game & Dedicated Server)

Dragonwilds (and the Windows Dedicated Server under Proton/Wine) runs on Linux
through Steam's Proton. UE4SS 4.0 and RuneSchema run inside the Proton prefix
as normal Windows x64 DLLs. Every RuneSchema DLL ships uncompressed, so Wine
loads them directly. Helpy.exe runs inside the same Proton prefix as the game.

Proton ships its own built-in dwmapi.dll and loads it instead of UE4SS 4.0's
dwmapi.dll unless told otherwise, so UE4SS never starts. There are two ways to
configure UE4SS 4.0's dwmapi.dll override for both the game and dedicated server.

Install
1. Install UE4SS 4.0 (with dwmapi.dll) into RSDragonwilds/Binaries/Win64.
2. Install RuneSchema:
   - Vortex FOMOD: choose "Linux (Steam / Proton / Steam Deck)", then pick how
     Proton should load UE4SS 4.0's dwmapi.dll in the next step. Your choice is
     saved in NEXT-STEP.txt here.
   - Manual: copy RuneSchema to RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema,
     then copy the contents of RuneSchema-Proton into that RuneSchema folder.
3. Start Dragonwilds (or the Dedicated Server) once with Proton and close it so
   Steam initializes its Proton prefix (steamapps/compatdata/<appid>/pfx).

Way 1: UE4SS 4.0 dwmapi.dll setup script (recommended, no launch option)
   In a terminal, from the game or dedicated server folder (steamapps/common/<folder>), run:
     sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh --fix

   Or to configure ONLY the UE4SS 4.0 dwmapi.dll override (supports --check, --apply, --revert):
     sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/use-ue4ss-dwmapi.sh --apply

   What it does:
   - Enables RuneSchema : 1 in UE4SS's Mods/mods.txt (preserving other mods).
   - Adds per-executable DllOverrides ("dwmapi"="native,builtin") in the Proton
     prefix's user.reg for every *-Shipping.exe in Binaries/Win64 (covering both
     RSDragonwilds-Win64-Shipping.exe and RSDragonwildsServer-Win64-Shipping.exe).
   - Leaves Helpy.exe using Wine's built-in dwmapi.dll (never injects UE4SS into Helpy).
   - Finds Proton prefixes across Steam, Steam Deck SD cards, and Flatpak Steam.
     For custom Wine/Lutris/server prefixes, pass: --prefix /path/to/pfx
   - Backs up every modified file once as *.before-runeschema and edits the
     current file in place. Re-run with --fix if a Proton update resets user.reg.

Way 2: Steam launch option
   In Steam, open Dragonwilds (or Dragonwilds Dedicated Server) > Properties >
   General > Launch Options and set:
     WINEDLLOVERRIDES="dwmapi=n,b" %command%
   Then enable RuneSchema in mods.txt without touching the Proton prefix:
     sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh --fix --no-prefix

   (RuneSchema automatically strips dwmapi from WINEDLLOVERRIDES when launching
    Helpy.exe under Wine/Proton so Helpy never loads UE4SS's proxy DLL.)

Check (read-only)
   Run proton-setup.sh with no options at any time to verify:
   - UE4SS 4.0 dwmapi.dll and UE4SS.dll are present (warns on conflicting legacy proxies)
   - Every RuneSchema/plugin DLL is uncompressed (no UPX)
   - UE4SS exports match RuneSchema's imports (via check-ue4ss-abi.py when python3 is installed)
   - RuneSchema is enabled in mods.txt and the Proton prefix override is active

Troubleshooting
   Add PROTON_LOG=1 before %command% and include ~/steam-<appid>.log alongside
   UE4SS.log, RuneSchema's log, and your Proton version when reporting an issue.
