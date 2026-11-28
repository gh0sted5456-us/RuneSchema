RuneSchema on Linux and Steam Deck (Proton)

Dragonwilds runs on Linux through Steam's Proton. UE4SS and RuneSchema run
inside it as normal Windows DLLs. RuneSchema's DLLs are uncompressed, so Wine
loads them directly. Helpy.exe runs in the same Proton prefix as the game.

Proton has its own dwmapi.dll and uses it instead of UE4SS's unless told
otherwise, so UE4SS never starts. There are two ways to fix that. Pick one.

Install
1. Install UE4SS into RSDragonwilds/Binaries/Win64 as usual.
2. Install RuneSchema:
   - Vortex: choose "Steam on Linux / Steam Deck", then pick one of the two
     ways below in the next step. Your choice is saved in NEXT-STEP.txt here.
   - By hand: copy the RuneSchema folder to
     RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema, then copy the
     contents of RuneSchema-Proton into it.
3. Start Dragonwilds once with Proton and close it. That creates the game's
   Proton prefix.

Way 1: setup script (recommended, no launch option)
   In a terminal, from the game folder (steamapps/common/<game>), run:
     sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh --fix
   It enables RuneSchema in UE4SS's mods.txt and adds a DLL override for the
   game's executable to its Proton prefix (compatdata/<appid>/pfx/user.reg), so
   only Dragonwilds prefers UE4SS's dwmapi.dll. Every file it changes is backed
   up first as *.before-runeschema. Run it with the game closed. If a Proton
   update ever undoes it, run it again.

Way 2: Steam launch option
   In Steam, open Dragonwilds > Properties > General > Launch Options and set:
     WINEDLLOVERRIDES="dwmapi=n,b" %command%
   Then enable RuneSchema in mods.txt, leaving Proton's settings alone:
     sh RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh --fix --no-prefix

Check
   Run proton-setup.sh without options at any time. It only reads files and
   reports problems: missing UE4SS, packed DLLs, RuneSchema not enabled, or a
   UE4SS build that lacks functions RuneSchema needs (check-ue4ss-abi.py reads
   both DLLs without loading them; it needs python3). If your UE4SS uses a
   different proxy, such as dinput8.dll, the script uses that name.

If something fails, add PROTON_LOG=1 before %command% and include
~/steam-<appid>.log with UE4SS.log and RuneSchema's log when you report it.
Note the Proton version you used.
