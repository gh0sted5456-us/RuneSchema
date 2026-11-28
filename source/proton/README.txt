RuneSchema on Linux and Steam Deck (Proton)

Dragonwilds runs on Linux through Steam's Proton. UE4SS and RuneSchema run
inside it as normal Windows DLLs. RuneSchema's DLLs are uncompressed, so Wine
loads them directly. Helpy.exe runs in the same Proton prefix as the game.

1. Install UE4SS into RSDragonwilds/Binaries/Win64 as usual.
2. Install RuneSchema and choose "Steam on Linux / Steam Deck" in the installer.
3. In a terminal, run:
     sh "<game folder>/RSDragonwilds/Binaries/Win64/ue4ss/Mods/RuneSchema/tools/proton/proton-setup.sh" --fix
   It checks the install, enables RuneSchema in UE4SS's mods.txt (after a
   backup) and prints the launch option for your UE4SS build.
4. In Steam, open Dragonwilds > Properties > General > Launch Options and paste
   the line it printed, usually:
     WINEDLLOVERRIDES="dwmapi=n,b" %command%
   Without it, Proton uses its own dwmapi.dll and UE4SS never starts.

Without --fix the script only reads files. check-ue4ss-abi.py compares the
DLLs' exported functions without loading them; it needs python3.

If something fails, add PROTON_LOG=1 before %command% and include
~/steam-<appid>.log with UE4SS.log and RuneSchema's log when you report it.
Note the Proton version you used.
