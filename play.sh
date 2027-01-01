#!/usr/bin/env bash
# Starts the native Linux build (docs/LINUX.md). Run it from anywhere:
#
#   ./play.sh                          play; saves in ~/.local/share/tomodachi-recomp/userdata
#   ./play.sh --game <id>             another game (scripts/games.py lists them)
#   ./play.sh --userdata <folder>      another save folder
#   ./play.sh --help                   every option (they are scripts/run.py's)
#
# The game's output is shown here and also kept in ~/.local/share/tomodachi-recomp/last_run.log (attach it to a bug report).
set -uo pipefail

REPO="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
GAME=tomodachi; take=0
for arg in "$@"; do
    if [ "$take" = 1 ]; then GAME="$arg"; take=0; fi
    case "$arg" in --game) take=1 ;; --game=*) GAME="${arg#--game=}" ;; esac
done
PY="$REPO/deps/venv/bin/python"

[ -x "$PY" ] || { echo "deps/venv is missing: run scripts/linux/install.sh <your dump folder> first" >&2; exit 1; }
DATA="$("$PY" "$REPO/scripts/games.py" --field "$GAME" data)" || exit 2
mkdir -p "$DATA"
"$REPO/scripts/linux/update.sh" --daily >/dev/null 2>&1 &      # a notice when a new release is out, at most once a day
"$PY" "$REPO/scripts/run.py" "$@" 2>&1 | tee "$DATA/last_run.log"
exit "${PIPESTATUS[0]}"
