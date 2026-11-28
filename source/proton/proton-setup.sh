#!/bin/sh
# RuneSchema on Linux and Steam Deck (Proton): checks the install and gets UE4SS
# loading under Proton. Without --fix it only reads files.
#
#   sh proton-setup.sh                 check only
#   sh proton-setup.sh --fix           enable RuneSchema in mods.txt and tell the game's
#                                      Proton prefix to load UE4SS's DLL (no launch option)
#   sh proton-setup.sh --fix --no-prefix
#                                      enable RuneSchema only; use the Steam launch option
#
# Every file it changes is backed up first (*.before-runeschema).
set -u
fix=0; prefix=1
for arg in "$@"; do
    case "$arg" in
        --fix) fix=1;;
        --no-prefix) prefix=0;;
        *) printf 'Unknown option: %s\n' "$arg"; exit 2;;
    esac
done
here=$(cd "$(dirname "$0")" && pwd)
runeschema=$(cd "$here/../.." && pwd)   # .../ue4ss/Mods/RuneSchema
mods=$(cd "$runeschema/.." && pwd)      # .../ue4ss/Mods
ue4ss=$(cd "$mods/.." && pwd)           # .../ue4ss
bin=$(cd "$ue4ss/.." && pwd)            # .../RSDragonwilds/Binaries/Win64
problems=0
say() { printf '%s\n' "$*"; }
bad() { printf 'PROBLEM: %s\n' "$*"; problems=$((problems + 1)); }
# Wine looks files up without regard to case; this finds a file the same way.
find_ci() { ls -1 "$1" 2>/dev/null | grep -i -x -F "$2" | head -n 1; }
backup() { [ -e "$1.before-runeschema" ] || cp "$1" "$1.before-runeschema"; }

say "RuneSchema Proton check"
say "  RuneSchema: $runeschema"
[ -f "$runeschema/dlls/main.dll" ] || bad "dlls/main.dll is missing. Reinstall RuneSchema."
case "$bin" in */Binaries/Win64) ;; *) bad "RuneSchema is not under Binaries/Win64/ue4ss/Mods. Steam on Linux uses Win64.";; esac

# UE4SS loads through a proxy DLL next to the game executable. Proton loads its
# own copy of that DLL unless told to prefer the game's.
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
    backup "$mods/$list" &&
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

# The game's Proton prefix: <library>/steamapps/compatdata/<appid>/pfx. The app id comes
# from the appmanifest whose installdir is this game's folder.
game=$(cd "$bin/../../.." && pwd)       # .../steamapps/common/<game>
steamapps=$(cd "$game/../.." 2>/dev/null && pwd)
pfx=""
if [ -n "$steamapps" ] && [ -d "$steamapps/compatdata" ]; then
    folder=$(basename "$game")
    for manifest in "$steamapps"/appmanifest_*.acf; do
        [ -f "$manifest" ] || continue
        if grep -q "\"installdir\"[[:space:]]*\"$folder\"" "$manifest"; then
            appid=$(sed -n 's/.*"appid"[[:space:]]*"\([0-9]*\)".*/\1/p' "$manifest" | head -n 1)
            [ -n "$appid" ] && [ -d "$steamapps/compatdata/$appid/pfx" ] && pfx="$steamapps/compatdata/$appid/pfx"
        fi
    done
    # Fallback: the prefix that holds Dragonwilds' own AppData.
    if [ -z "$pfx" ]; then
        for candidate in "$steamapps"/compatdata/*/pfx; do
            [ -d "$candidate/drive_c/users/steamuser/AppData/Local/RSDragonwilds" ] && { pfx=$candidate; break; }
        done
    fi
fi
exe=$(ls -1 "$bin" 2>/dev/null | grep -i -- '-Shipping\.exe$' | head -n 1)

# Per-game override in the prefix's user.reg: only the game's process prefers the native DLL.
override=0
if [ -n "$pfx" ] && [ -n "$exe" ] && [ -n "$proxy" ] && [ -f "$pfx/user.reg" ]; then
    # awk reads these from the environment, which keeps the registry's double backslashes.
    RS_SECTION="[Software\\\\Wine\\\\AppDefaults\\\\$exe\\\\DllOverrides]"; RS_LINE="\"$proxy\"=\"native,builtin\""; RS_KEY="\"$proxy\"="
    export RS_SECTION RS_LINE RS_KEY
    has_override() {
        awk '
            BEGIN { s = ENVIRON["RS_SECTION"]; k = ENVIRON["RS_LINE"] }
            index($0, "[") == 1 { inside = (index(tolower($0), tolower(s)) == 1) }
            inside && tolower($0) == tolower(k) { found = 1 }
            END { exit !found }' "$pfx/user.reg"
    }
    if has_override; then
        override=1; say "  The Proton prefix loads UE4SS's $proxy.dll for $exe."
    elif [ $fix = 1 ] && [ $prefix = 1 ]; then
        if pgrep -x wineserver >/dev/null 2>&1; then
            bad "Proton is running. Close the game, then run this again."
        else
            backup "$pfx/user.reg"
            tmp="$pfx/user.reg.runeschema-tmp"
            awk '
                BEGIN { s = ENVIRON["RS_SECTION"]; k = ENVIRON["RS_LINE"]; key = ENVIRON["RS_KEY"] }
                index($0, "[") == 1 { if (inside && !done) { print k; done = 1 }
                                      inside = (index(tolower($0), tolower(s)) == 1); print; next }
                inside && index(tolower($0), tolower(key)) == 1 { if (!done) { print k; done = 1 }; next }
                inside && $0 == "" && !done { print k; done = 1 }
                { print }
                END { if (inside && !done) { print k; done = 1 }
                      if (!done) { print ""; print s; print k } }' "$pfx/user.reg.before-runeschema" > "$tmp" &&
            mv "$tmp" "$pfx/user.reg" && has_override && override=1 &&
            say "  Told the Proton prefix to load UE4SS's $proxy.dll for $exe (backup: user.reg.before-runeschema)."
            [ $override = 1 ] || bad "Could not update $pfx/user.reg. Use the launch option below instead."
        fi
    fi
elif [ $fix = 1 ] && [ $prefix = 1 ]; then
    if [ -z "$pfx" ]; then say "  The game's Proton prefix wasn't found. Start Dragonwilds once with Proton, then run this again."
    elif [ -z "$exe" ]; then say "  No *-Shipping.exe in $bin, so the prefix wasn't changed."
    fi
fi

say ""
if [ $override = 1 ]; then
    say "UE4SS will load without a launch option. If a Proton update ever undoes this,"
    say "run this script with --fix again, or use the launch option instead:"
else
    say "Set this as Dragonwilds' launch option in Steam (Properties > General > Launch Options):"
fi
say ""
say "    WINEDLLOVERRIDES=\"${proxy:-dwmapi}=n,b\" %command%"
say ""
say "Add PROTON_LOG=1 before %command% to write ~/steam-<appid>.log if something fails to load."
if [ $problems -gt 0 ]; then say ""; say "$problems problem(s) found."; exit 1; fi
say "No problems found."
