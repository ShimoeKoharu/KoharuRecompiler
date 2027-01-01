#!/usr/bin/env bash
# One .desktop file, the only thing that gives a program its own picture in a Linux file manager.
#   shortcut.sh <file to write> <name> <comment> <program> <icon: a picture file or an icon name> [<text to add>]
set -euo pipefail
quote() { printf '%s' "$1" | sed -e 's/[\\"`$]/\\&/g' -e 's/\\/\\\\/g' -e 's/%/%%/g'; }      # the format's two rounds of escaping
plain() { printf '%s' "$1" | sed 's/\\/\\\\/g'; }
cat > "$1" <<EOF
[Desktop Entry]
Type=Application
Name=$2
Comment=$3
Exec="$(quote "$4")"
Icon=$(plain "$5")
Terminal=false
Categories=Game;
${6:-}
EOF
chmod +x "$1"                                  # KDE starts it without asking; GNOME wants it marked as trusted
command -v gio >/dev/null && gio set "$1" metadata::trusted true 2>/dev/null || true
