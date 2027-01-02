#!/usr/bin/env python3
"""Start the built game: the launcher (TomodachiLauncher.exe) of the install location, or the game itself.

    python scripts/run.py                     the launcher ("Tomodachi Life Launcher.exe" does this)
    python scripts/run.py --direct            the game without the launcher, until you quit (the log in <build>\\logs)
    python scripts/run.py --direct --userdata <folder> --seconds 60     a test run with a save folder you can lose

The install location is <repo>\\build or the folder chosen in the installer window (build_location.txt). The saves, the keys and
PC Settings are in the player's own folder, games.py home(): %APPDATA%\\koharu, a folder for each game in it.

Linux (./play.sh runs this): the game of <repo>/build-linux (setup.py --target linux) on Vulkan, its output in the terminal,
the saves in ~/.local/share/koharu/<game>/userdata.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import games  # noqa: E402
import setup  # noqa: E402  (moved_state)

EXE, GAME_DLL, LAUNCHER = 'tomodachi_native.exe', 'tomodachi_game.dll', 'TomodachiLauncher.exe'
LINUX = sys.platform.startswith('linux')


def tell(text):
    """Said in the terminal, or in a small window when the game was started by its shortcut (Windows, pythonw: there is no terminal)."""
    if sys.stdout is not None:
        print(text)
    else:
        import ctypes
        ctypes.windll.user32.MessageBoxW(None, text, 'KoharuRecompiler', 0x30)


def refresh_mods(build, env):
    """A mod folder the player put in or changed by hand: its tables are merged before the game reads them (modlib.py)."""
    try:
        import modlib
        modlib.Library(build=build, root=env.get('TOMO_MODS')).refresh()
    except Exception as e:                     # the game starts all the same
        print('mods: the shared tables were not made again: %s' % e)


def read_state(build):
    """<build>/state.json; when the program's folder was moved since, its paths are put right and written back."""
    path = os.path.join(build, 'state.json')
    with open(path) as f:
        state, moved = setup.moved_state(json.load(f), build)
    if moved:
        try:
            with open(path + '.tmp', 'w') as f:
                json.dump(state, f, indent=1)
            os.replace(path + '.tmp', path)
        except OSError:                        # a folder that cannot be written to: right for this start all the same
            pass
    return state


def named_program(work, g):
    """The game's program under the name "Koharu: <game>". Discord shows a game by its program's file name: this was
    "tomodachi_native" for every game. A second name of the same file (a copy where the disk has no hard links), made
    again after a build; the program itself when neither can be made."""
    exe, named = os.path.join(work, 'tomodachi_native'), os.path.join(work, 'Koharu: ' + g.name.replace('/', '-'))
    try:
        if os.path.exists(named):
            if os.path.samefile(exe, named):
                return named
            os.remove(named)
        try:
            os.link(exe, named)
        except OSError:
            shutil.copy2(exe, named)
        return named
    except OSError:
        return exe


def main_linux(a, g):
    build = os.path.abspath(a.build or g.build_dir(True))
    work = os.path.join(build, 'work')
    if not (os.path.isfile(os.path.join(work, 'tomodachi_native')) and os.path.isfile(os.path.join(build, 'state.json'))):
        print('The game is not built yet (looked in %s): run scripts/linux/install.sh <your dump folder> first.' % build)
        return 1
    gone = [f for f in ('tomodachi_game.so', 'ssbu_glslang.so') if not os.path.isfile(os.path.join(work, f))]
    if gone:
        print('The game files are incomplete: %s missing in %s. Run scripts/linux/install.sh again: it makes them again.' % (', '.join(gone), work))
        return 1
    state = read_state(build)
    env = {k: v for k, v in os.environ.items() if not k.startswith(('RECOMP_', 'SSBU_'))}
    env['SSBU_ROMFS'] = state['dump']['romfs']
    env['KOHARU_GAME_NAME'] = g.name
    if not a.userdata:
        for line in g.adopt():
            print(line)
    env.update(g.env(a.userdata))
    env['SDL_APP_ID'] = g.app_id()         # the window belongs to install_desktop.sh's menu entry: its name and picture in the taskbar
    env['SSBU_RENDERER'] = 'vk'                    # (the OpenGL renderer is Windows only)
    env['SSBU_OS_CONSOLE_CORES'] = '1'
    env['SSBU_KEYBOARD_PLAYER'] = '1'
    if os.path.isdir(os.path.join(build, 'sysdata', 'fonts')):
        env['SSBU_FONTS'] = os.path.join(build, 'sysdata', 'fonts')
    for kv in a.env:
        k, _, v = kv.partition('=')
        env[k] = v
    os.makedirs(env['SSBU_USERDATA'], exist_ok=True)
    refresh_mods(build, env)
    cmd = [named_program(work, g), os.path.join(build, 'binaries', state.get('game_version', '1.0.0'), 'main.elf'), str(a.seconds)]
    sys.stdout.flush()
    os.chdir(work)
    os.execve(cmd[0], cmd, env)                # in this program's place: Discord took a waiting run.py for the game


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--direct', action='store_true', help='start the game itself, not the launcher')
    ap.add_argument('--build', help='build folder (default: the install location of build_location.txt, else <repo>/build)')
    ap.add_argument('--userdata', help='the save folder (default: the game\'s own, games.py data_dir)')
    ap.add_argument('--seconds', type=int, default=0, help='stop after this many seconds (0 = play until you quit)')
    ap.add_argument('--env', action='append', default=[], help='NAME=VALUE for the game, may be repeated')
    games.add_option(ap)
    a = ap.parse_args()
    g = games.get(a.game)
    if LINUX:
        return main_linux(a, g)
    build = os.path.abspath(a.build or g.build_dir(False))
    work = os.path.join(build, 'work')
    if not (os.path.isfile(os.path.join(work, EXE)) and os.path.isfile(os.path.join(build, 'state.json'))):
        tell('%s is not built yet (looked in %s). Open KoharuRecompiler and press "Build the game".' % (g.name, build))
        return 1
    gone = [f for f in (GAME_DLL, 'SDL3.dll') if not os.path.isfile(os.path.join(work, f))]
    if gone:
        tell('The game files are incomplete: %s missing in %s.\n'
             'Usually an antivirus removed it (Windows Security > Virus & threat protection > Protection history: restore it\n'
             'and allow it), or the installation stopped before the end. Open KoharuRecompiler and press "Build the\n'
             'game": it makes the missing files again in a few minutes.' % (', '.join(gone), work))
        return 1
    if g.id == games.DEFAULT and not a.direct and os.path.isfile(os.path.join(work, LAUNCHER)):      # (the launcher is Tomodachi Life's)
        subprocess.Popen([os.path.join(work, LAUNCHER)], cwd=work, close_fds=True)
        return 0
    state = read_state(build)
    env = {k: v for k, v in os.environ.items() if not k.startswith(('RECOMP_', 'SSBU_'))}
    romfs = state['dump']['romfs']
    if not os.path.isdir(romfs) and os.path.isdir(os.path.join(build, 'dump', 'romfs')):
        romfs = os.path.join(build, 'dump', 'romfs')       # the folder was moved: state.json still names the old place
    env['SSBU_ROMFS'] = romfs
    env['KOHARU_GAME_NAME'] = g.name
    if not a.userdata:
        for line in g.adopt():
            print(line)
    env.update(g.env(a.userdata))
    env['SSBU_OS_CONSOLE_CORES'] = '1'
    env['SSBU_KEYBOARD_PLAYER'] = '1'
    if os.path.isdir(os.path.join(build, 'sysdata', 'fonts')):
        env['SSBU_FONTS'] = os.path.join(build, 'sysdata', 'fonts')
    for kv in a.env:
        k, _, v = kv.partition('=')
        env[k] = v
    os.makedirs(env['SSBU_USERDATA'], exist_ok=True)
    refresh_mods(build, env)
    logs = os.path.join(build, 'logs')
    os.makedirs(logs, exist_ok=True)
    log = os.path.join(logs, time.strftime('game_%Y%m%d_%H%M%S.log'))
    print('Playing. The game log goes to %s. Close the game window to quit.' % log)
    exe = os.path.join(work, EXE)
    try:                                       # as the launcher: its copy, for which the install prepared the shaders (kept per exe name)
        shutil.copy2(exe, os.path.join(work, 'tomodachi_play.exe'))
        exe = os.path.join(work, 'tomodachi_play.exe')
    except OSError:                            # (the copy is running: the exe itself)
        pass
    cmd = [exe, os.path.join(build, 'binaries', state.get('game_version', '1.0.0'), 'main.elf'), str(a.seconds)]
    t0 = time.time()
    with open(log, 'wb') as out:
        # as the launcher starts it: the game is a console program, and its output goes to the log: no empty black window beside it
        p = subprocess.run(cmd, cwd=work, env=env, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT, creationflags=0x08000000)
    print('game exited with code %d after %.0f s' % (p.returncode, time.time() - t0))
    return p.returncode


if __name__ == '__main__':
    sys.exit(main())
