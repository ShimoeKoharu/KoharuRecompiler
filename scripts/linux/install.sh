#!/usr/bin/env bash
# The whole Linux install in one command (docs/LINUX.md): the build's dependencies (scripts/linux/install_deps.sh, asks
# for sudo once), your game files unpacked into build-linux (when you give packages), the game built from them
# (scripts/setup.py --target linux, about 40 minutes, resumable: run it again after an interruption), and "Tomodachi Life" in
# your application menu (scripts/linux/install_desktop.sh).
#
#   scripts/linux/install.sh <game.xci|.nsp> [<update.nsp>]   your own packages; needs your console's prod.keys in ~/.switch
#   scripts/linux/install.sh <dump folder>                    a folder that holds exefs/ and romfs/ (no keys needed)
#   options:  --no-system      you installed the system packages yourself
#             --no-menu-entry  do not add it to the application menu and the desktop
#             --game=<id>      which game (scripts/games.py lists them; without it Tomodachi Life)
#             --jobs=<n>       compile this many files at once (fewer: less memory and a more usable PC meanwhile)
#             --yes            never ask in the terminal (the installer window, ./KoharuRecompiler.sh, uses it)
#             --print-plan     only say which files would be used
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
usage() { sed -n '2,14p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2; }
bad() { echo "$1" >&2; exit 2; }

INPUTS=() DEPS_OPTS=() PLAN=0 MENU=1 ASK=1 JOBS=() GAME=tomodachi
for arg in "$@"; do
    case "$arg" in
        --no-system|--steamos-host) DEPS_OPTS+=("$arg") ;;
        --no-menu-entry) MENU=0 ;;
        --yes) DEPS_OPTS+=(--yes) ASK=0 ;;
        --jobs=[1-9]*) JOBS=(--jobs "${arg#--jobs=}") ;;
        --game=*) GAME="${arg#--game=}" ;;
        --print-plan) PLAN=1 ;;
        -*) bad "unknown option $arg" ;;
        *) [ -e "$arg" ] || bad "not found: $arg"
           INPUTS+=("$(realpath -- "$arg")") ;;
    esac
done
field() { python3 "$REPO/scripts/games.py" --field "$GAME" "$1"; }
BUILD="$(field build)" || exit 2
NAME="$(field short)"
export KOHARU_GAME="$GAME"                     # every script started from here works on this game
DUMP="" BASE="" UPDATE=""
case "${#INPUTS[@]}" in
    1) if [ -d "${INPUTS[0]}" ]; then DUMP="${INPUTS[0]}"; else BASE="${INPUTS[0]}"; fi ;;
    2) BASE="${INPUTS[0]}" UPDATE="${INPUTS[1]}"
       { [ -f "$BASE" ] && [ -f "$UPDATE" ]; } || bad "give one dump folder, or the game's file and its update's file" ;;
    *) usage ;;
esac
if [ -n "$DUMP" ] && ! { [ -d "$DUMP/exefs" ] && [ -d "$DUMP/romfs" ]; }; then
    bad "$DUMP has no exefs and romfs folders in it"
fi
if [ "$PLAN" = 1 ]; then
    [ -z "$DUMP" ] || echo "dump=$DUMP"
    [ -z "$BASE" ] || echo "base=$BASE"
    [ -z "$UPDATE" ] || echo "update=$UPDATE"
    [ "$GAME" = tomodachi ] || echo "build=$BUILD"
    exit 0
fi

# SteamOS (Steam Deck): the build runs in a distrobox container (install_deps.sh says why). It is made here and the install goes
# on inside it: a list of commands to paste lost its last line to `distrobox enter`, which starts a shell (issue #39).
. /etc/os-release
if [ "${ID:-}" = steamos ] && { [ "${#DEPS_OPTS[@]}" = 0 ] || [ "${DEPS_OPTS[*]}" = --yes ]; }; then
    command -v distrobox >/dev/null || { echo "This SteamOS has no distrobox (SteamOS 3.5 and newer include it): docs/LINUX.md, Steam Deck" >&2; exit 1; }
    distrobox list | grep -w tomodachi >/dev/null || distrobox create --yes --no-entry --name tomodachi --image docker.io/library/archlinux:latest
    cd "$REPO"
    [ "$MENU" = 1 ] || INPUTS+=(--no-menu-entry)
    [ "${#JOBS[@]}" = 0 ] || INPUTS+=("--jobs=${JOBS[1]}")
    [ "$ASK" = 1 ] || INPUTS+=(--yes)
    INPUTS+=("--game=$GAME")
    unset TOMO_SUDO                            # the container's own sudo asks for nothing
    exec distrobox enter tomodachi -- "$REPO/scripts/linux/install.sh" "${INPUTS[@]}"
fi
"$REPO/scripts/linux/install_deps.sh" ${DEPS_OPTS[@]+"${DEPS_OPTS[@]}"}
PY="$REPO/deps/venv/bin/python"

if [ -n "$BASE" ]; then
    # one folder for each set of packages, named after their names, sizes and dates: adding the update never reuses the old one
    TAG="$(for f in "$BASE" ${UPDATE:+"$UPDATE"}; do stat -L -c '%n %s %Y' -- "$f"; done | sha256sum | cut -c1-12)"
    DUMP="$BUILD/dump-$TAG"
    if [ -d "$DUMP" ]; then
        echo "Game files already unpacked: $DUMP"
    else
        mkdir -p "$BUILD"
        "$PY" "$REPO/tools/extract/dump_folder.py" "$BASE" ${UPDATE:+"$UPDATE"} "$DUMP"
    fi
fi
"$PY" "$REPO/scripts/system_parts.py" --game "$GAME" --build "$BUILD" ${BASE:+"$BASE"} ${UPDATE:+"$UPDATE"}   # (the console's Mii parts, for a game that needs them)
"$PY" "$REPO/scripts/setup.py" --target linux --game "$GAME" --dump "$DUMP" ${JOBS[@]+"${JOBS[@]}"}
if [ "$GAME" != tomodachi ]; then MENU=0      # (a menu entry only for a game that can be played)
elif [ "$MENU" = 1 ]; then "$REPO/scripts/linux/install_desktop.sh"; else "$REPO/scripts/linux/install_desktop.sh" --folder-only; fi
echo
echo "Installed. Start the game with: $REPO/play.sh$([ "$GAME" = tomodachi ] || echo " --game $GAME")$([ "$MENU" = 0 ] || echo " (or $NAME in your application menu)")"
