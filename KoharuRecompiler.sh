#!/usr/bin/env bash
# Opens the installer window (scripts/installer_gui.py): choose your own game files, press Build, play.
# Without a window: scripts/linux/install.sh <game file> [<update file>]
REPO="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
say() {
    echo "$1" >&2
    if command -v kdialog >/dev/null; then kdialog --title "KoharuRecompiler" --sorry "$1"
    elif command -v zenity >/dev/null; then zenity --error --no-markup --title="KoharuRecompiler" --text="$1"; fi 2>/dev/null
    exit 1
}
command -v python3 >/dev/null || say "Python is needed. Install the package python3, then open the installer again."
if ! python3 -c 'import tkinter' 2>/dev/null; then
    . /etc/os-release
    case " ${ID:-} ${ID_LIKE:-} " in
        *" arch "*) CMD="sudo pacman -S tk" ;;
        *" debian "*|*" ubuntu "*) CMD="sudo apt install python3-tk" ;;
        *" fedora "*) CMD="sudo dnf install python3-tkinter" ;;
        *) CMD="your system's package for Python's tkinter" ;;
    esac
    say "One small package is missing. Install it, then open the installer again:  $CMD"
fi
"$REPO/scripts/linux/install_desktop.sh" --moved >/dev/null 2>&1 || true      # the folder was moved: the game's menu entry follows
exec python3 "$REPO/scripts/installer_gui.py"
