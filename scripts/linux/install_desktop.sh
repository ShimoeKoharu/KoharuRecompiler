#!/usr/bin/env bash
# Adds a built game to your application menu, your desktop and this folder, with its picture: a desktop entry in ~/.local/share/applications that
# starts the native Linux build. The saves and the output of the last start (last_run.log) are in the game's data folder:
# ~/.local/share/koharu/<game>. Inside a distrobox container (Steam Deck) the entry starts the game in it.
#
#   scripts/linux/install_desktop.sh [--game <id>]   install (again); without --game Tomodachi Life (scripts/games.py lists the games)
#   ... --folder-only   only the one in this folder
#   ... --remove        remove them (saves are kept)
#   scripts/linux/install_desktop.sh --moved         every game's: put them right if this folder was moved or renamed, else do nothing
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
GAME=tomodachi DO=all
while [ $# -gt 0 ]; do
    case "$1" in
        --game) GAME="${2:?--game needs a name}"; shift ;;
        --game=*) GAME="${1#--game=}" ;;
        --folder-only|--moved|--remove) DO="${1#--}" ;;
        --again) DO=again ;;                   # (--moved's: only those that are there)
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
    shift
done
field() { python3 "$REPO/scripts/games.py" --field "$GAME" "$1"; }

if [ "$DO" = moved ]; then
    for GAME in $(python3 "$REPO/scripts/games.py" | cut -d' ' -f1); do
        l="$(field data)/launch.sh"
        [ -f "$l" ] || l="$(field old)/launch.sh"      # (older versions' place)
        [ -f "$l" ] || continue
        old="$(sed -n 's/^exec .*"\(\/.*\)\/play\.sh" .*/\1/p' "$l")"
        { [ -n "$old" ] && [ "$old" != "$REPO" ] && [ ! -e "$old/play.sh" ]; } || continue      # (another copy that is still there keeps its entry)
        echo "this folder was moved (it was $old): the menu entries of $GAME are made again"
        "$0" --game "$GAME" --again || true    # (a game whose build is gone does not stop the others)
    done
    exit 0
fi

DATA="$(field data)" && ID="$(field app)" && NAME="$(field short)" && LONG="$(field name)" && BUILD="$(field build)" && OLD="$(field old)" || exit 2
ENTRY="$APPS/$ID.desktop"
old_scripts() { rm -f "${OLD:?}/launch.sh" "${OLD:?}/update_app.sh"; rmdir "$OLD" "$(dirname "$OLD")/koharu-recompiler" 2>/dev/null || true; }      # nothing starts them now
FILE="$NAME.desktop"
DESK="$(command -v xdg-user-dir >/dev/null && xdg-user-dir DESKTOP || echo "$HOME/Desktop")"
{ [ -d "$DESK" ] && [ "$(realpath "$DESK")" != "$(realpath "$HOME")" ]; } || DESK=""      # no desktop folder: none made

if [ "$DO" = remove ]; then
    rm -f "$ENTRY" "$DATA/launch.sh" "$DATA/update_app.sh" "${REPO:?}/${FILE:?}"
    old_scripts
    [ -z "$DESK" ] || rm -f "${DESK:?}/${FILE:?}"
    echo "removed $ENTRY (saves in $DATA/userdata are kept)"
    exit 0
fi
[ -x "$BUILD/work/tomodachi_native" ] || { echo "no Linux build in $BUILD: run scripts/linux/install.sh first" >&2; exit 1; }

python3 "$REPO/scripts/games.py" --adopt "$GAME" || true
mkdir -p "$DATA"
PLAY="\"$REPO/play.sh\""
[ "$GAME" = tomodachi ] || PLAY="$PLAY --game $GAME"
RUN="exec $PLAY \"\$@\""
UPD="\"$REPO/scripts/linux/update.sh\""
if [ -n "${CONTAINER_ID:-}" ] && command -v distrobox-export >/dev/null 2>&1; then     # distrobox: the menu is the host's
    RUN="exec distrobox enter $CONTAINER_ID -- $PLAY \"\$@\""
    UPD="distrobox enter $CONTAINER_ID -- \"$REPO/scripts/linux/update.sh\""
fi
# small scripts, so that the desktop entry holds no quoting of paths with spaces
printf '#!/bin/sh\n%s\n' "$RUN" > "$DATA/launch.sh"
printf '#!/bin/sh\n%s > "%s/update.log" 2>&1 && r="Update finished." || r="The update stopped: see %s/update.log."\ncommand -v notify-send >/dev/null 2>&1 && notify-send "KoharuRecompiler" "$r"\n' "$UPD" "$DATA" "$DATA" > "$DATA/update_app.sh"
chmod +x "$DATA/launch.sh" "$DATA/update_app.sh"
ICON="$REPO/assets/builder/256.png"            # the project's own icon, as the installer's: no game art
make() { "$REPO/scripts/linux/shortcut.sh" "$1" "$NAME" "$LONG, native Linux build" "$DATA/launch.sh" "$ICON" "${2:-}"; }
make "$REPO/$FILE"                             # in this folder: the game with its picture in the file manager
[ "$DO" != folder-only ] || { echo "made $REPO/$FILE"; exit 0; }
if [ "$DO" = all ] || [ -f "$ENTRY" ]; then
    mkdir -p "$APPS"
    # StartupWMClass: the running game's window gets the same picture in the taskbar (scripts/run.py SDL_APP_ID)
    make "$ENTRY" "StartupWMClass=$ID
Actions=Update;

[Desktop Action Update]
Name=Update to the newest release
Exec=\"$DATA/update_app.sh\""
    command -v update-desktop-database >/dev/null && update-desktop-database "$APPS" 2>/dev/null || true
fi
[ "$DO" = all ] || [ -z "$DESK" ] || [ -f "$DESK/$FILE" ] || DESK=""
[ -z "$DESK" ] || make "$DESK/$FILE"
old_scripts
echo "installed $ENTRY${DESK:+ and $DESK/$FILE}"
