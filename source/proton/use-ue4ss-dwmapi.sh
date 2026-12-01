#!/bin/sh
# Configure Steam/Proton to load UE4SS 4.0's dwmapi.dll instead of Proton/Steam's
# built-in dwmapi.dll for RuneScape: Dragonwilds (both game client and Windows
# Dedicated Server).
#
#   sh use-ue4ss-dwmapi.sh                 check current dwmapi.dll override status
#   sh use-ue4ss-dwmapi.sh --apply         configure Proton prefix for all Shipping executables
#                                          (RSDragonwilds-Win64-Shipping.exe and/or
#                                           RSDragonwildsServer-Win64-Shipping.exe)
#   sh use-ue4ss-dwmapi.sh --revert        remove the per-exe dwmapi override from user.reg
#   sh use-ue4ss-dwmapi.sh --prefix <dir>  specify a custom Proton/Wine prefix (.../pfx)
#   sh use-ue4ss-dwmapi.sh --exe <name>    target an additional Shipping executable name
#   sh use-ue4ss-dwmapi.sh --force         skip running-wineserver safety check
set -u

mode="check"
prefix_arg=""
extra_args=""
force=0

usage() {
    cat <<'EOF'
Usage: sh use-ue4ss-dwmapi.sh [--check | --apply | --revert] [--prefix <path>] [--exe <name>] [--force]
  --check            Read-only check of UE4SS 4.0 dwmapi.dll and Proton prefix overrides (default)
  --apply            Configure Proton prefix user.reg to prefer UE4SS 4.0's dwmapi.dll for game & server
  --revert           Remove per-exe dwmapi overrides written by RuneSchema from user.reg
  --prefix <path>    Explicit Proton/Wine prefix directory (e.g. .../compatdata/<appid>/pfx)
  --exe <name>       Also target a specific executable name (e.g. RSDragonwildsServer-Win64-Shipping.exe)
  --force            Skip running-wineserver safety check
  -h, --help         Show this help
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --check) mode="check" ;;
        --apply|--fix) mode="apply" ;;
        --revert) mode="revert" ;;
        --force) force=1 ;;
        --prefix)
            shift
            [ $# -gt 0 ] || { printf 'Missing path after --prefix\n'; exit 2; }
            prefix_arg=$1
            ;;
        --prefix=*)
            prefix_arg=${1#--prefix=}
            ;;
        --exe)
            shift
            [ $# -gt 0 ] || { printf 'Missing executable name after --exe\n'; exit 2; }
            extra_args="$extra_args
$1"
            ;;
        --exe=*)
            extra_args="$extra_args
${1#--exe=}"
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
bin=$(cd "$here/../../../../.." && pwd) # .../RSDragonwilds/Binaries/Win64

if [ "$mode" = "apply" ]; then
    set -- --dwmapi-only --force-proxy dwmapi
    [ "$force" -eq 1 ] && set -- "$@" --force
    [ -n "$prefix_arg" ] && set -- "$@" --prefix "$prefix_arg"
    OLD_IFS=$IFS
    IFS='
'
    for exe in $extra_args; do
        [ -n "$exe" ] && set -- "$@" --exe "$exe"
    done
    IFS=$OLD_IFS
    exec sh "$here/proton-setup.sh" "$@"
fi

if [ "$mode" = "check" ]; then
    set -- --force-proxy dwmapi
    [ -n "$prefix_arg" ] && set -- "$@" --prefix "$prefix_arg"
    OLD_IFS=$IFS
    IFS='
'
    for exe in $extra_args; do
        [ -n "$exe" ] && set -- "$@" --exe "$exe"
    done
    IFS=$OLD_IFS
    exec sh "$here/proton-setup.sh" "$@"
fi

# --revert: remove per-exe "dwmapi"= entries for Dragonwilds Shipping executables from user.reg.
game=$(cd "$bin/../../.." && pwd)
steamapps=$(cd "$game/../.." 2>/dev/null && pwd || true)
folder=$(basename "$game")
pfx=""

if [ -n "$prefix_arg" ]; then
    if [ -d "$prefix_arg/pfx" ] && [ -f "$prefix_arg/pfx/user.reg" ]; then
        pfx="$prefix_arg/pfx"
    else
        pfx=$prefix_arg
    fi
else
    [ -n "${STEAM_COMPAT_DATA_PATH:-}" ] && [ -d "$STEAM_COMPAT_DATA_PATH/pfx" ] && pfx="$STEAM_COMPAT_DATA_PATH/pfx"
    if [ -z "$pfx" ] && [ -n "$steamapps" ] && [ -d "$steamapps" ]; then
        for manifest in "$steamapps"/appmanifest_*.acf; do
            [ -f "$manifest" ] || continue
            if grep -i -q "\"installdir\"[[:space:]]*\"$folder\"" "$manifest"; then
                appid=$(sed -n 's/.*"appid"[[:space:]]*"\([0-9]*\)".*/\1/p' "$manifest" | head -n 1)
                for root in \
                    "$steamapps" \
                    "${HOME:-}/.local/share/Steam/steamapps" \
                    "${HOME:-}/.steam/steam/steamapps" \
                    "${HOME:-}/.steam/root/steamapps" \
                    "${HOME:-}/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps"
                do
                    if [ -n "$appid" ] && [ -d "$root/compatdata/$appid/pfx" ]; then
                        pfx="$root/compatdata/$appid/pfx"
                        break
                    fi
                done
                [ -n "$pfx" ] && break
            fi
        done
    fi
fi

if [ -z "$pfx" ] || [ ! -f "$pfx/user.reg" ]; then
    printf 'PROBLEM: Could not find Proton prefix user.reg. Pass --prefix <path> to revert a specific prefix.\n'
    exit 1
fi

exes=$(ls -1 "$bin" 2>/dev/null | grep -i -- '-Shipping\.exe$' | sort -u || true)
if [ -n "$extra_args" ]; then
    exes=$(printf '%s\n%s\n' "$exes" "$extra_args" | sed '/^[[:space:]]*$/d' | sort -u)
fi
if [ -z "$exes" ]; then
    exes="RSDragonwilds-Win64-Shipping.exe
RSDragonwildsServer-Win64-Shipping.exe"
fi

[ -e "$pfx/user.reg.before-runeschema" ] || cp -p "$pfx/user.reg" "$pfx/user.reg.before-runeschema"

OLD_IFS=$IFS
IFS='
'
for exe in $exes; do
    [ -n "$exe" ] || continue
    RS_SECTION="[Software\\\\Wine\\\\AppDefaults\\\\$exe\\\\DllOverrides]"
    export RS_SECTION
    tmp_reg="$pfx/user.reg.runeschema-tmp"
    if awk '
        BEGIN { s = ENVIRON["RS_SECTION"] }
        index($0, "[") == 1 { inside = (index(tolower($0), tolower(s)) == 1); print; next }
        inside && index(tolower($0), "\"dwmapi\"=") == 1 { next }
        { print }' "$pfx/user.reg" > "$tmp_reg" && mv "$tmp_reg" "$pfx/user.reg"; then
        printf 'Removed dwmapi.dll override for %s in %s/user.reg.\n' "$exe" "$pfx"
    else
        rm -f "$tmp_reg"
        printf 'PROBLEM: Could not update %s/user.reg.\n' "$pfx"
        exit 1
    fi
done
IFS=$OLD_IFS
printf 'Done. Steam/Proton will now use its built-in dwmapi.dll unless WINEDLLOVERRIDES is set.\n'
