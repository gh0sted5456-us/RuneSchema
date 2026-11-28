#!/bin/sh
# RuneSchema on Linux and Steam Deck (Proton): checks the install and prints the
# Steam launch option UE4SS needs. Read-only unless you pass --fix, which only
# adds "RuneSchema : 1" to UE4SS's mods.txt (after a backup).
#
#   sh proton-setup.sh          check and print the launch option
#   sh proton-setup.sh --fix    also enable RuneSchema in mods.txt
set -u
fix=0; [ "${1:-}" = "--fix" ] && fix=1
here=$(cd "$(dirname "$0")" && pwd)
runeschema=$(cd "$here/../.." && pwd)   # .../ue4ss/Mods/RuneSchema
mods=$(cd "$runeschema/.." && pwd)      # .../ue4ss/Mods
ue4ss=$(cd "$mods/.." && pwd)           # .../ue4ss
bin=$(cd "$ue4ss/.." && pwd)            # .../Binaries/Win64
problems=0
say() { printf '%s\n' "$*"; }
bad() { printf 'PROBLEM: %s\n' "$*"; problems=$((problems + 1)); }
# Wine looks files up without regard to case; this finds a file the same way.
find_ci() { ls -1 "$1" 2>/dev/null | grep -i -x -F "$2" | head -n 1; }

say "RuneSchema Proton check"
say "  RuneSchema: $runeschema"
[ -f "$runeschema/dlls/main.dll" ] || bad "dlls/main.dll is missing. Reinstall RuneSchema."
case "$bin" in */Binaries/Win64) ;; *) bad "RuneSchema is not under Binaries/Win64/ue4ss/Mods. Steam on Linux uses Win64.";; esac

# UE4SS loads through a proxy DLL next to the game executable. Proton loads its
# own copy of that DLL unless the launch option says to prefer the game's.
proxy=""
for name in dwmapi.dll dinput8.dll xinput1_3.dll version.dll; do
    if [ -n "$(find_ci "$bin" "$name")" ]; then proxy=${name%.dll}; break; fi
done
host=""
for dir in "$ue4ss" "$bin"; do
    found=$(find_ci "$dir" UE4SS.dll); if [ -n "$found" ]; then host="$dir/$found"; break; fi
done
if [ -z "$proxy" ]; then bad "No UE4SS proxy DLL (dwmapi.dll or dinput8.dll) in $bin. Install UE4SS first."; fi
if [ -z "$host" ]; then bad "UE4SS.dll was not found in $ue4ss. Install UE4SS first."; fi

# Packed (UPX) DLLs are not loaded reliably by Wine; RuneSchema ships them uncompressed.
for dll in "$runeschema/dlls/main.dll"; do
    if [ -f "$dll" ] && head -c 4096 "$dll" | grep -a -q 'UPX0'; then bad "$dll is UPX-packed. Use a current RuneSchema package."; fi
done

# UE4SS reads mods.txt to decide which mods to start.
list=$(find_ci "$mods" mods.txt)
if [ -z "$list" ]; then
    if [ $fix = 1 ]; then printf 'RuneSchema : 1\n' > "$mods/mods.txt"; say "  Created mods.txt with RuneSchema enabled."
    else bad "UE4SS has no Mods/mods.txt. Run again with --fix to create it."; fi
elif grep -i -q '^[[:space:]]*RuneSchema[[:space:]]*:[[:space:]]*1' "$mods/$list"; then
    say "  RuneSchema is enabled in $list."
elif [ $fix = 1 ]; then
    cp "$mods/$list" "$mods/$list.before-runeschema" &&
    { grep -i -v '^[[:space:]]*RuneSchema[[:space:]]*:' "$mods/$list.before-runeschema"; printf 'RuneSchema : 1\n'; } > "$mods/$list" &&
    say "  Enabled RuneSchema in $list (backup: $list.before-runeschema)."
else
    bad "RuneSchema is not enabled in $mods/$list. Run again with --fix, or add the line: RuneSchema : 1"
fi

# The export check reads both DLLs; it never loads them.
if [ -n "$host" ] && [ -f "$runeschema/dlls/main.dll" ]; then
    if command -v python3 >/dev/null 2>&1; then
        if python3 "$here/check-ue4ss-abi.py" "$runeschema/dlls/main.dll" "$host" | grep -q '"CompatibleExports": true'; then
            say "  UE4SS exports everything RuneSchema needs."
        else
            bad "This UE4SS build does not export what RuneSchema needs. Install the UE4SS version RuneSchema lists."
        fi
    else
        say "  (python3 not found; skipped the UE4SS export check.)"
    fi
fi

say ""
say "Set this as Dragonwilds' launch option in Steam (Properties > General > Launch Options):"
say ""
say "    WINEDLLOVERRIDES=\"${proxy:-dwmapi}=n,b\" %command%"
say ""
say "On Steam Deck, set it the same way in Game Mode or Desktop Mode. Add PROTON_LOG=1 before"
say "%command% to write ~/steam-<appid>.log if something fails to load."
if [ $problems -gt 0 ]; then say ""; say "$problems problem(s) found."; exit 1; fi
say "No problems found."
