#!/usr/bin/env bash
# Adds "Tomodachi Life" to your application menu, your desktop and this folder, with its picture: a desktop entry in ~/.local/share/applications that starts the native
# Linux build (saves in ~/.local/share/tomodachi-recomp/userdata, the game's output of the last start in
# ~/.local/share/tomodachi-recomp/last_run.log). Inside a distrobox container (Steam Deck) the entry starts the game in it.
#
#   scripts/linux/install_desktop.sh             install (again, after moving this folder)
#   scripts/linux/install_desktop.sh --folder-only   only the one in this folder
#   scripts/linux/install_desktop.sh --moved         put them right if this folder was moved or renamed, else do nothing
#   scripts/linux/install_desktop.sh --remove    remove them (saves are kept)
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
APPS="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}/tomodachi-recomp"
ENTRY="$APPS/tomodachi-recomp.desktop"
FILE="Tomodachi Life.desktop"
DESK="$(command -v xdg-user-dir >/dev/null && xdg-user-dir DESKTOP || echo "$HOME/Desktop")"
{ [ -d "$DESK" ] && [ "$(realpath "$DESK")" != "$(realpath "$HOME")" ]; } || DESK=""      # no desktop folder: none made

if [ "${1:-}" = "--moved" ]; then
    [ -f "$DATA/launch.sh" ] || exit 0
    old="$(sed -n 's/^exec .*"\(\/.*\)\/play\.sh" .*/\1/p' "$DATA/launch.sh")"
    { [ -n "$old" ] && [ "$old" != "$REPO" ] && [ ! -e "$old/play.sh" ]; } || exit 0      # (another copy that is still there keeps its entry)
    echo "this folder was moved (it was $old): the menu entries are made again"
    if [ -f "$ENTRY" ]; then exec "$0"; else exec "$0" --folder-only; fi
fi
if [ "${1:-}" = "--remove" ]; then
    rm -f "$ENTRY" "$DATA/launch.sh" "$DATA/update_app.sh" "${REPO:?}/${FILE:?}"
    [ -z "$DESK" ] || rm -f "${DESK:?}/${FILE:?}"
    echo "removed $ENTRY (saves in $DATA/userdata are kept)"
    exit 0
fi
[ -x "$REPO/build-linux/work/tomodachi_native" ] || { echo "no Linux build in $REPO/build-linux: run scripts/linux/install.sh first" >&2; exit 1; }

mkdir -p "$DATA"
RUN="exec \"$REPO/play.sh\" \"\$@\""
UPD="\"$REPO/scripts/linux/update.sh\""
if [ -n "${CONTAINER_ID:-}" ] && command -v distrobox-export >/dev/null 2>&1; then     # distrobox: the menu is the host's
    RUN="exec distrobox enter $CONTAINER_ID -- \"$REPO/play.sh\" \"\$@\""
    UPD="distrobox enter $CONTAINER_ID -- \"$REPO/scripts/linux/update.sh\""
fi
# small scripts, so that the desktop entry holds no quoting of paths with spaces
printf '#!/bin/sh\n%s\n' "$RUN" > "$DATA/launch.sh"
printf '#!/bin/sh\n%s > "%s/update.log" 2>&1 && r="Update finished." || r="The update stopped: see %s/update.log."\ncommand -v notify-send >/dev/null 2>&1 && notify-send "Tomodachi Life" "$r"\n' "$UPD" "$DATA" "$DATA" > "$DATA/update_app.sh"
chmod +x "$DATA/launch.sh" "$DATA/update_app.sh"
ICON="$REPO/assets/builder/256.png"            # the project's own icon, as the installer's: no game art
make() { "$REPO/scripts/linux/shortcut.sh" "$1" "Tomodachi Life" "Tomodachi Life: Living the Dream, native Linux build" "$DATA/launch.sh" "$ICON" "${2:-}"; }
make "$REPO/$FILE"                             # in this folder: the game with its picture in the file manager
[ "${1:-}" != "--folder-only" ] || { echo "made $REPO/$FILE"; exit 0; }
mkdir -p "$APPS"
# StartupWMClass: the running game's window gets the same picture in the taskbar (scripts/run.py SDL_APP_ID)
make "$ENTRY" "StartupWMClass=tomodachi-recomp
Actions=Update;

[Desktop Action Update]
Name=Update to the newest release
Exec=\"$DATA/update_app.sh\""
[ -z "$DESK" ] || make "$DESK/$FILE"
command -v update-desktop-database >/dev/null && update-desktop-database "$APPS" 2>/dev/null || true
echo "installed $ENTRY${DESK:+ and $DESK/$FILE}"
