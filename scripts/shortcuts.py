#!/usr/bin/env python3
"""Desktop and Start menu shortcuts for a game and the installer (used by scripts/install.py; Linux: scripts/linux/install_desktop.sh).

    python scripts/shortcuts.py [--game <id>] [--dry-run]

Tomodachi Life: "Tomodachi Life.lnk" (its launcher, TomodachiLauncher.exe) on the desktop and in the Start menu (Programs), and "Tomodachi Life -
Installer.lnk" (the launcher too: its INSTALL) in the Start menu. Every other game: a shortcut with its name on the desktop and in the Start menu that
runs scripts/run.py for it, without a console window. Idempotent: a shortcut that exists is written again.

deps/shortcuts.json keeps this folder's place and the games with shortcuts: when the folder was moved, the builder makes them again (moved()).

The launcher makes them (TomodachiLauncher.exe --shortcut, by COM): no PowerShell during an install. Environment override for tests: SSBU_SHORTCUT_DIRS=<dir>[;<dir>...]
puts the shortcuts into those folders instead of the real desktop and Start menu.
Only the standard library is used. Nothing is written outside the folders named above.
"""
import json
import os
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import games  # noqa: E402

PLAY_NAME = 'Tomodachi Life.lnk'
INSTALL_NAME = 'Tomodachi Life - Installer.lnk'


def quiet_python(repo=REPO):
    """The Python the games are started with, without a console window where there is one."""
    found = [os.path.join(repo, 'deps', 'python'), os.path.join(repo, 'deps', 'venv', 'Scripts'), os.path.dirname(sys.executable)]
    return next((p for n in ('pythonw.exe', 'python.exe') for p in (os.path.join(d, n) for d in found) if os.path.isfile(p)), sys.executable)


def plan(repo=REPO, g=None):
    """-> list of dict(dir, name, maker, target, args, cwd, desc, icon); dir is a real folder or '@desktop' / '@programs'."""
    import build_location
    g = g or games.get()
    first = g.id == games.DEFAULT
    # the launcher itself (no console window), of the install location, else the one the release unpacked; it installs what
    # is missing too, so both shortcuts open it (1.0.0's Installer shortcut named Install Tomodachi Life.bat: rewritten)
    want = os.path.join(build_location.get(repo) if first else g.build_dir(False), 'work', 'TomodachiLauncher.exe')
    exe = next((p for p in (want, os.path.join(repo, 'build', 'work', 'TomodachiLauncher.exe')) if os.path.isfile(p)), want)
    # the logo's .ico, since the launcher's own icon cannot be written while it runs the install
    ico = os.path.join(os.path.dirname(want if not first else exe), 'tomodachi.ico')
    icon = ico if os.path.isfile(ico) else exe if os.path.isfile(exe) else ''
    play = {'name': PLAY_NAME, 'maker': exe, 'target': exe, 'args': '', 'cwd': os.path.dirname(exe), 'desc': g.name + ', native PC build', 'icon': icon}
    if not first:
        play.update(name=g.short + '.lnk', target=quiet_python(repo), args='"%s" --game %s' % (os.path.join(repo, 'scripts', 'run.py'), g.id), cwd=repo)
    inst = dict(play, name=INSTALL_NAME, desc='Install, repair or update Tomodachi Life native (INSTALL)')
    over = [d for d in (os.environ.get('SSBU_SHORTCUT_DIRS') or '').split(os.pathsep) if d]
    if over:
        return [dict(it, dir=d) for d in over for it in ((play, inst) if first else (play,))]
    return [dict(play, dir='@desktop'), dict(play, dir='@programs')] + ([dict(inst, dir='@programs')] if first else [])


def create_all(repo=REPO, dry=False, g=None):
    """Make the shortcuts; -> list of result lines ('created <path>', 'ok <path>', 'would create <dir>\\<name>', 'fail ...')."""
    g = g or games.get()
    items = plan(repo, g)
    if dry:
        return ['would create %s -> %s' % (os.path.join(it['dir'], it['name']), it['target']) for it in items]
    if os.name != 'nt':
        return ['fail shortcuts are only made on Windows']
    out = []
    for it in items:
        if not os.path.isfile(it['maker']):
            out.append('fail %s (no launcher: %s)' % (it['name'], it['maker']))
            continue
        r = subprocess.run([it['maker'], '--shortcut', it['dir'], it['name'], it['target'], it['cwd'], it['desc'], it['icon'], it['args']],
                           capture_output=True, text=True, errors='replace', encoding='utf-8', timeout=120)
        out += [l.strip() for l in r.stdout.splitlines() if l.strip()] or ['fail %s (launcher exit %d)' % (it['name'], r.returncode)]
    if not any(l.startswith('fail') for l in out):
        remember(repo, g.id)
    return out


def recorded(repo=REPO):
    """(where the folder was when its shortcuts were made, the games that have some)"""
    try:
        with open(os.path.join(repo, 'deps', 'shortcuts.json'), encoding='utf-8') as f:
            d = json.load(f)
        return d['folder'], [i for i in d['games'] if i in games.BY_ID]
    except (OSError, ValueError, KeyError, TypeError):
        return '', []


def remember(repo, *ids):
    folder, have = recorded(repo)
    try:
        os.makedirs(os.path.join(repo, 'deps'), exist_ok=True)
        with open(os.path.join(repo, 'deps', 'shortcuts.json'), 'w', encoding='utf-8') as f:
            json.dump({'folder': repo, 'games': sorted(set(ids) | set(have))}, f)
    except OSError:                                # without it only the repair after a move is missing
        pass


def moved(repo=REPO):
    """The folder was moved or renamed: its shortcuts are made again. -> the games they were made for"""
    folder, have = recorded(repo)
    if not have or os.path.normcase(folder) == os.path.normcase(repo) or os.path.exists(os.path.join(folder, 'scripts', 'run.py')):
        return []                                  # (another copy that is still there keeps its shortcuts)
    for i in have:
        create_all(repo, g=games.get(i))
    return have


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--dry-run', action='store_true')
    games.add_option(ap)
    a = ap.parse_args(argv)
    res = create_all(dry=a.dry_run, g=games.get(a.game))
    for l in res:
        print(l.encode('ascii', 'replace').decode('ascii'))
    return 1 if any(l.startswith('fail') for l in res) else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
