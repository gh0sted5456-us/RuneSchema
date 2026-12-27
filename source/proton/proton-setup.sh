#!/bin/sh
# RuneSchema on Linux and Steam Deck (Proton): checks the install and configures
# UE4SS 4.0 (dwmapi.dll) and RuneSchema for both Dragonwilds client and Windows
# Dedicated Server running under Proton. Without --fix or --dwmapi-only it only
# reads files.
#
#   sh proton-setup.sh                        check only (read-only)
#   sh proton-setup.sh --fix                  enable RuneSchema in mods.txt and configure the
#                                             Proton prefix to load UE4SS 4.0's dwmapi.dll
#                                             instead of Steam/Proton's built-in dwmapi.dll
#                                             for both game and dedicated server executables
#   sh proton-setup.sh --dwmapi-only          configure only the Proton prefix dwmapi.dll override
#   sh proton-setup.sh --fix --no-prefix      enable RuneSchema in mods.txt only (for Steam launch option)
#   sh proton-setup.sh --prefix <path> ...    use an explicit Proton/Wine prefix (.../pfx)
#   sh proton-setup.sh --exe <name> ...       also configure a specific Shipping executable name
#   sh proton-setup.sh --force                skip the running-wineserver safety check
#
# Every file modified is backed up once (*.before-runeschema) and edited in place
# so later changes to mods.txt or user.reg are never overwritten.
set -u

fix=0
prefix=1
mods_step=1
force=0
custom_prefix=""
extra_exes=""
forced_proxy=""

usage() {
    cat <<'EOF'
Usage: sh proton-setup.sh [options]
  (no options)           Read-only check of UE4SS, RuneSchema DLLs, ABI, mods.txt, and Proton prefix
  --fix                  Enable RuneSchema in mods.txt and configure Proton prefix DLL override
  --dwmapi-only          Configure only the UE4SS 4.0 dwmapi.dll override in the Proton prefix
  --no-prefix            Do not edit user.reg; print the Steam launch option instead
  --prefix <path>        Explicit Proton/Wine prefix directory (e.g. .../compatdata/<appid>/pfx)
  --exe <filename.exe>   Additional executable name to receive the per-exe DLL override
  --force-proxy <name>   Override proxy DLL base name (default: detected, preferring dwmapi)
  --force                Proceed even if a wineserver appears active
  -h, --help             Show this help
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --fix) fix=1 ;;
        --dwmapi-only) fix=1; mods_step=0; prefix=1 ;;
        --no-prefix) prefix=0 ;;
        --force) force=1 ;;
        --prefix)
            shift
            [ $# -gt 0 ] || { printf 'Missing path after --prefix\n'; exit 2; }
            custom_prefix=$1
            ;;
        --prefix=*)
            custom_prefix=${1#--prefix=}
            ;;
        --exe)
            shift
            [ $# -gt 0 ] || { printf 'Missing executable name after --exe\n'; exit 2; }
            extra_exes="$extra_exes
$1"
            ;;
        --exe=*)
            extra_exes="$extra_exes
${1#--exe=}"
            ;;
        --force-proxy)
            shift
            [ $# -gt 0 ] || { printf 'Missing proxy name after --force-proxy\n'; exit 2; }
            forced_proxy=${1%.dll}
            ;;
        --force-proxy=*)
            forced_proxy=${1#--force-proxy=}
            forced_proxy=${forced_proxy%.dll}
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            printf 'Unknown option: %s\n' "$1"
            usage
            exit 2
            ;;
    esac
    shift
done

here=$(cd "$(dirname "$0")" && pwd)
runeschema=$(cd "$here/../.." && pwd)   # .../ue4ss/Mods/RuneSchema
mods=$(cd "$runeschema/.." && pwd)      # .../ue4ss/Mods
ue4ss=$(cd "$mods/.." && pwd)           # .../ue4ss
bin=$(cd "$ue4ss/.." && pwd)            # .../RSDragonwilds/Binaries/Win64
problems=0

say() { printf '%s\n' "$*"; }
warn() { printf 'NOTE: %s\n' "$*"; }
bad() { printf 'PROBLEM: %s\n' "$*"; problems=$((problems + 1)); }

# Wine looks files up without regard to case; this finds a file the same way.
find_ci() { ls -1 "$1" 2>/dev/null | grep -i -x -F "$2" | head -n 1; }
backup_once() { [ -e "$1.before-runeschema" ] || cp -p "$1" "$1.before-runeschema"; }

is_pe_file() {
    [ -f "$1" ] && [ -s "$1" ] && [ "$(dd if="$1" bs=2 count=1 2>/dev/null)" = "MZ" ]
}

prefix_wineserver_running() {
    target_pfx=$1
    if [ -r /proc/self/stat ]; then
        for pid_dir in /proc/[0-9]*; do
            [ -r "$pid_dir/comm" ] || continue
            comm=$(cat "$pid_dir/comm" 2>/dev/null || true)
            [ "$comm" = "wineserver" ] || continue
            if [ -r "$pid_dir/environ" ] && tr '\0' '\n' < "$pid_dir/environ" 2>/dev/null | grep -F -q "$target_pfx"; then
                return 0
            fi
            # Fallback if environ is unreadable: check open cwd/fd references to the prefix.
            if [ -d "$pid_dir/fd" ] && ls -l "$pid_dir/fd" 2>/dev/null | grep -F -q "$target_pfx"; then
                return 0
            fi
        done
        return 1
    fi
    pgrep -x wineserver >/dev/null 2>&1
}

say "RuneSchema Proton setup and check"
say "  RuneSchema: $runeschema"
say "  Binaries:   $bin"

[ -f "$runeschema/dlls/main.dll" ] || bad "dlls/main.dll is missing. Reinstall RuneSchema."
case "$bin" in
    */Binaries/Win64) ;;
    *) bad "RuneSchema is not under Binaries/Win64/ue4ss/Mods. Steam on Linux/Proton (game and server) uses Win64." ;;
esac

# UE4SS 4.0 loads through dwmapi.dll next to the game/server executable.
# Proton loads its own built-in dwmapi.dll unless told to prefer the game's copy.
proxy=""
proxy_file=""
extra_proxies=""
if [ -n "$forced_proxy" ]; then
    proxy=$forced_proxy
    found_proxy=$(find_ci "$bin" "$proxy.dll")
    [ -n "$found_proxy" ] && proxy_file="$bin/$found_proxy"
else
    for name in dwmapi.dll dinput8.dll xinput1_3.dll version.dll; do
        found=$(find_ci "$bin" "$name")
        if [ -n "$found" ]; then
            if [ -z "$proxy" ]; then
                proxy=${name%.dll}
                proxy_file="$bin/$found"
            else
                extra_proxies="$extra_proxies $found"
            fi
        fi
    done
fi

host=""
for dir in "$ue4ss" "$bin"; do
    found=$(find_ci "$dir" UE4SS.dll)
    if [ -n "$found" ]; then host="$dir/$found"; break; fi
done

if [ -z "$proxy" ] || [ -z "$proxy_file" ]; then
    bad "No UE4SS proxy DLL (dwmapi.dll for UE4SS 4.0) found in $bin. Install UE4SS 4.0 first."
elif ! is_pe_file "$proxy_file"; then
    bad "$proxy_file is empty or not a valid Windows DLL. Reinstall UE4SS."
else
    say "  UE4SS proxy: $proxy_file"
    if [ "$proxy" != "dwmapi" ]; then
        warn "Found legacy proxy $proxy.dll instead of UE4SS 4.0's dwmapi.dll. Using $proxy."
    fi
fi

if [ -n "$extra_proxies" ]; then
    warn "Multiple proxy DLLs found in $bin ($proxy.dll and$extra_proxies). Remove stale UE4SS proxy DLLs if UE4SS loads twice or crashes."
fi

if [ -z "$host" ]; then
    bad "UE4SS.dll was not found in $ue4ss. Install UE4SS first."
else
    say "  UE4SS host:  $host"
fi

# Packed (UPX) DLLs are not loaded reliably by Wine; RuneSchema ships every DLL uncompressed.
packed_count=0
dll_list=$(find "$runeschema" -type f -name '*.dll' 2>/dev/null | sort)
OLD_IFS=$IFS
IFS='
'
for dll in $dll_list; do
    [ -f "$dll" ] || continue
    if head -c 4096 "$dll" 2>/dev/null | grep -a -q -E 'UPX0|UPX1'; then
        bad "$dll is UPX-packed. Use a current uncompressed RuneSchema package."
        packed_count=$((packed_count + 1))
    fi
done
IFS=$OLD_IFS
if [ "$packed_count" -eq 0 ] && [ -f "$runeschema/dlls/main.dll" ]; then
    say "  RuneSchema DLLs are uncompressed (Wine/Proton compatible)."
fi

# UE4SS reads mods.txt to decide which mods to start.
if [ "$mods_step" -eq 1 ]; then
    list=$(find_ci "$mods" mods.txt)
    if [ -z "$list" ]; then
        if [ "$fix" -eq 1 ]; then
            printf 'RuneSchema : 1\n' > "$mods/mods.txt"
            say "  Created mods.txt with RuneSchema enabled."
        else
            bad "UE4SS has no Mods/mods.txt. Run again with --fix to create it."
        fi
    elif grep -i -q '^[[:space:]]*RuneSchema[[:space:]]*:[[:space:]]*1\([[:space:]]*#.*\)\?[[:space:]]*$' "$mods/$list"; then
        say "  RuneSchema is enabled in $list."
    elif [ "$fix" -eq 1 ]; then
        backup_once "$mods/$list"
        tmp_mods="$mods/$list.runeschema-tmp"
        # Edit the CURRENT mods.txt so any mods added after the first run are preserved.
        if { grep -i -v '^[[:space:]]*RuneSchema[[:space:]]*:' "$mods/$list" || true; printf 'RuneSchema : 1\n'; } > "$tmp_mods" && mv "$tmp_mods" "$mods/$list"; then
            say "  Enabled RuneSchema in $list (first-run backup: $list.before-runeschema)."
        else
            rm -f "$tmp_mods"
            bad "Could not update $mods/$list."
        fi
    else
        bad "RuneSchema is not enabled in $mods/$list. Run again with --fix, or add the line: RuneSchema : 1"
    fi
fi

# The export check reads both DLLs without loading them.
if [ -n "$host" ] && [ -f "$runeschema/dlls/main.dll" ]; then
    if [ ! -f "$here/check-ue4ss-abi.py" ]; then
        warn "check-ue4ss-abi.py not found beside proton-setup.sh; skipped the UE4SS export check."
    elif command -v python3 >/dev/null 2>&1; then
        if python3 "$here/check-ue4ss-abi.py" "$runeschema/dlls/main.dll" "$host" 2>/dev/null | grep -q '"CompatibleExports": true'; then
            say "  UE4SS exports everything RuneSchema needs."
        else
            bad "This UE4SS build does not export what RuneSchema needs. Install the supported UE4SS 4.0 build."
        fi
    else
        warn "python3 not found; skipped the UE4SS export check."
    fi
fi

# Locate the Proton prefix: supports same Steam library, Steam Deck SD card -> internal compatdata,
# Flatpak Steam, STEAM_COMPAT_DATA_PATH, dedicated server appmanifests, and --prefix overrides.
game=$(cd "$bin/../../.." && pwd)       # .../steamapps/common/<game or server>
steamapps=$(cd "$game/../.." 2>/dev/null && pwd || true)
folder=$(basename "$game")
pfx=""
found_appid=""

if [ -n "$custom_prefix" ]; then
    if [ -d "$custom_prefix/pfx" ] && [ -f "$custom_prefix/pfx/user.reg" ]; then
        pfx="$custom_prefix/pfx"
    else
        pfx=$custom_prefix
    fi
    if [ ! -d "$pfx" ]; then
        bad "Custom prefix directory does not exist: $pfx"
        pfx=""
    fi
else
    if [ -n "${STEAM_COMPAT_DATA_PATH:-}" ] && [ -d "$STEAM_COMPAT_DATA_PATH/pfx" ]; then
        pfx="$STEAM_COMPAT_DATA_PATH/pfx"
    fi

    # Build ordered list of steamapps roots to inspect for appmanifest and compatdata.
    steam_roots=""
    for root in \
        "$steamapps" \
        "${HOME:-}/.local/share/Steam/steamapps" \
        "${HOME:-}/.steam/steam/steamapps" \
        "${HOME:-}/.steam/root/steamapps" \
        "${HOME:-}/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps"
    do
        [ -n "$root" ] && [ -d "$root" ] || continue
        steam_roots="$steam_roots
$root"
    done

    # Match appmanifest_*.acf in the game's steamapps library first, then check compatdata across all roots.
    if [ -z "$pfx" ] && [ -n "$steamapps" ] && [ -d "$steamapps" ]; then
        for manifest in "$steamapps"/appmanifest_*.acf; do
            [ -f "$manifest" ] || continue
            if grep -i -q "\"installdir\"[[:space:]]*\"$folder\"" "$manifest"; then
                appid=$(sed -n 's/.*"appid"[[:space:]]*"\([0-9]*\)".*/\1/p' "$manifest" | head -n 1)
                if [ -n "$appid" ]; then
                    found_appid=$appid
                    OLD_IFS=$IFS
                    IFS='
'
                    for root in $steam_roots; do
                        [ -n "$root" ] || continue
                        if [ -d "$root/compatdata/$appid/pfx" ]; then
                            pfx="$root/compatdata/$appid/pfx"
                            break
                        fi
                    done
                    IFS=$OLD_IFS
                fi
                [ -n "$pfx" ] && break
            fi
        done
    fi

    # Fallback: locate a prefix containing Dragonwilds' AppData directory.
    if [ -z "$pfx" ]; then
        OLD_IFS=$IFS
        IFS='
'
        for root in $steam_roots; do
            [ -n "$root" ] && [ -d "$root/compatdata" ] || continue
            for candidate in "$root"/compatdata/*/pfx; do
                if [ -d "$candidate/drive_c/users/steamuser/AppData/Local/RSDragonwilds" ]; then
                    pfx=$candidate
                    break
                fi
            done
            [ -n "$pfx" ] && break
        done
        IFS=$OLD_IFS
    fi
fi

# Collect ALL Shipping executables in Binaries/Win64 (covers both Game and Dedicated Server).
exes=$(ls -1 "$bin" 2>/dev/null | grep -i -- '-Shipping\.exe$' | sort -u || true)
if [ -n "$extra_exes" ]; then
    exes=$(printf '%s\n%s\n' "$exes" "$extra_exes" | sed '/^[[:space:]]*$/d' | sort -u)
fi

if [ -n "$pfx" ]; then
    say "  Proton prefix: $pfx"
    if [ ! -f "$pfx/drive_c/windows/system32/winsqlite3.dll" ] && [ ! -f "$pfx/drive_c/windows/system32/WINSQLITE3.DLL" ]; then
        warn "winsqlite3.dll was not found in this Proton prefix. Core RuneSchema and Helpy do not need it, but optional RSSaves.dll requires winsqlite3.dll."
    fi
fi

# Per-executable override in the prefix's user.reg: only Dragonwilds game/server processes
# prefer UE4SS's dwmapi.dll (Helpy.exe keeps Wine's built-in dwmapi.dll).
configured_count=0
target_count=0

if [ -n "$pfx" ] && [ -n "$exes" ] && [ -n "$proxy" ] && [ -f "$pfx/user.reg" ]; then
    OLD_IFS=$IFS
    IFS='
'
    for exe in $exes; do
        [ -n "$exe" ] || continue
        target_count=$((target_count + 1))
        RS_SECTION="[Software\\\\Wine\\\\AppDefaults\\\\$exe\\\\DllOverrides]"
        RS_LINE="\"$proxy\"=\"native,builtin\""
        RS_KEY="\"$proxy\"="
        export RS_SECTION RS_LINE RS_KEY

        has_override() {
            awk '
                BEGIN { s = ENVIRON["RS_SECTION"]; k = ENVIRON["RS_LINE"] }
                index($0, "[") == 1 { inside = (index(tolower($0), tolower(s)) == 1) }
                inside && tolower($0) == tolower(k) { found = 1 }
                END { exit !found }' "$pfx/user.reg"
        }

        if has_override; then
            configured_count=$((configured_count + 1))
            say "  Proton prefix loads UE4SS's $proxy.dll (native,builtin) for $exe."
        elif [ "$fix" -eq 1 ] && [ "$prefix" -eq 1 ]; then
            if [ "$force" -eq 0 ] && prefix_wineserver_running "$pfx"; then
                bad "Proton is currently running for this prefix. Close Dragonwilds (or pass --force), then run again."
                break
            else
                backup_once "$pfx/user.reg"
                tmp_reg="$pfx/user.reg.runeschema-tmp"
                # Edit CURRENT user.reg in place so later Proton/Wine registry updates are preserved.
                if awk '
                    BEGIN { s = ENVIRON["RS_SECTION"]; k = ENVIRON["RS_LINE"]; key = ENVIRON["RS_KEY"] }
                    index($0, "[") == 1 {
                        if (inside && !done) { print k; done = 1 }
                        inside = (index(tolower($0), tolower(s)) == 1)
                        print
                        next
                    }
                    inside && index(tolower($0), tolower(key)) == 1 {
                        if (!done) { print k; done = 1 }
                        next
                    }
                    inside && $0 == "" && !done { print k; done = 1 }
                    { print }
                    END {
                        if (inside && !done) { print k; done = 1 }
                        if (!done) { print ""; print s; print k }
                    }' "$pfx/user.reg" > "$tmp_reg" && mv "$tmp_reg" "$pfx/user.reg" && has_override; then
                    configured_count=$((configured_count + 1))
                    say "  Configured Proton prefix to load UE4SS's $proxy.dll instead of Steam/Proton's for $exe (first-run backup: user.reg.before-runeschema)."
                else
                    rm -f "$tmp_reg"
                    bad "Could not update $pfx/user.reg for $exe. Use the Steam launch option below instead."
                fi
            fi
        else
            warn "Proton prefix does not yet override $proxy.dll for $exe. Run with --fix (or use-ue4ss-dwmapi.sh --apply), or set the Steam launch option below."
        fi
    done
    IFS=$OLD_IFS
elif [ "$fix" -eq 1 ] && [ "$prefix" -eq 1 ]; then
    if [ -z "$pfx" ]; then
        say "  The Proton prefix was not found. Start Dragonwilds (or the Dedicated Server) once with Proton, close it, then run this again — or pass --prefix <path>."
    elif [ -z "$exes" ]; then
        say "  No *-Shipping.exe found in $bin, so the prefix was not changed (use --exe <name> to specify one)."
    elif [ ! -f "$pfx/user.reg" ]; then
        say "  $pfx/user.reg does not exist yet. Start the game/server once with Proton so Steam initializes the prefix."
    fi
fi

say ""
if [ "$target_count" -gt 0 ] && [ "$configured_count" -eq "$target_count" ]; then
    say "UE4SS 4.0 (${proxy:-dwmapi}.dll) will load automatically for all detected Shipping executables without a Steam launch option."
    say "If a Proton update ever resets the prefix, run this script with --fix (or sh use-ue4ss-dwmapi.sh --apply), or use the launch option:"
else
    say "To override via Steam instead, set Launch Options in Steam (Properties > General > Launch Options) for the game and/or Dedicated Server:"
fi
say ""
say "    WINEDLLOVERRIDES=\"${proxy:-dwmapi}=n,b\" %command%"
say ""
if [ -n "$found_appid" ]; then
    say "Add PROTON_LOG=1 before %command% to write ~/steam-$found_appid.log if something fails to load."
else
    say "Add PROTON_LOG=1 before %command% to write ~/steam-<appid>.log if something fails to load."
fi
if [ "$problems" -gt 0 ]; then
    say ""
    say "$problems problem(s) found."
    exit 1
fi
say "No problems found."
