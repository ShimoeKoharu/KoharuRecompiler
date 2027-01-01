#!/usr/bin/env bash
# Moves this folder to the newest release and builds again what changed (your game files, saves and settings stay). The
# Updates page of ./KoharuRecompiler.sh does the same.
#
#   scripts/linux/update.sh           update to the newest release, if there is one
#   scripts/linux/update.sh --check   only say whether there is one (exit 0: there is; 1: up to date or no network)
#   scripts/linux/update.sh --daily   the check play.sh runs in the background, at most once a day: a notice when there is one
exec python3 "$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/update.py" "$@"
