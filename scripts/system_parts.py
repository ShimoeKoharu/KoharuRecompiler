"""The parts of the console's own system a game asks for (Miitopia: the Mii parts its Mii maker is made with), out of files you have.

    python scripts/system_parts.py --game miitopia --build <build folder> [your game files, or folders ...]

They are not in the game's own .nsp. A cartridge image (.xci) of any game carries them, and so does a dump of the console's firmware.
Both builders run this after the game files are unpacked; it looks beside the files given, in Downloads, Desktop and Documents, and in
the folders your emulators know. Nothing found is no error: the build goes on, and this says what to add. Keys as in
tools/extract/romfs_extract.py.
"""
import argparse
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(os.path.dirname(HERE), 'tools', 'extract'))
import games  # noqa: E402

SKIP = {'romfs', 'exefs', 'work', 'deps', 'node_modules'}


def missing(game, build):
    return [t for t in game.system_titles if not os.path.isdir(os.path.join(build, 'sysdata', '%016x' % t))]


def places(given):
    """-> [(folder, depth)]: where to look. The two folders above a given file's own count too: games often have
    a folder each, with one for the game and one for its update inside (Games/<game>/Base/<file>)."""
    home = os.path.expanduser('~')
    out = []
    for p in given:
        p = os.path.abspath(p)
        d = p if os.path.isdir(p) else os.path.dirname(p)
        out.append((d, 2))
        for _ in range(2):
            d = os.path.dirname(d)
            if d in (home, os.path.dirname(home)) or os.path.dirname(d) == d:
                break                                # (not a whole home folder or drive)
            out.append((d, 2))
    return out + [(os.path.join(home, x), 2) for x in ('Downloads', 'Desktop', 'Documents')]


def cartridges(where, budget=60000, seconds=25):
    """Every .xci in those folders (only looked up by name here)."""
    out, seen, end = [], set(), time.time() + seconds
    for root, depth in where:
        base = os.path.abspath(root).rstrip(os.sep).count(os.sep)
        for cur, dirs, files in os.walk(root):
            budget -= len(dirs) + len(files)
            if budget < 0 or time.time() > end:
                return out
            dirs[:] = [] if cur.rstrip(os.sep).count(os.sep) - base >= depth else [d for d in dirs if d.lower() not in SKIP and not d.startswith('.')]
            for name in sorted(files):
                p = os.path.join(cur, name)
                if name.lower().endswith('.xci') and os.path.realpath(p) not in seen:
                    seen.add(os.path.realpath(p))
                    out.append(p)
    return out


def sources(given):
    import find_inputs
    emus = find_inputs.emulator_dirs()
    folders = [p for p in given if os.path.isdir(p)]
    firmware = [f['path'] for f in find_inputs.find_firmware(emus, folders) if f['kind'] == 'nca-folder']
    return firmware + cartridges([(d, 3) for d in find_inputs.game_dirs_from_configs(emus)] + places(given))


def get(game, build, given, say=print, look=sources):
    """-> True when the game has everything it asks for."""
    want = missing(game, build)
    if not want:
        return True
    say('system parts: %s needs the Mii parts of the console' % game.short)
    for source in look(given):                       # one at a time: a damaged file is no reason to stop
        try:
            import sysdata
            sysdata.extract([source], want, os.path.join(build, 'sysdata'), lambda s: None)
        except (Exception, SystemExit) as e:
            say('  %s: cannot be read (%s)' % (os.path.basename(source), str(e).splitlines()[0][:120] if str(e) else type(e).__name__))
        if len(missing(game, build)) < len(want):
            say('  found in %s' % os.path.basename(source))
        want = missing(game, build)
        if not want:
            return True
    say('  NOT FOUND: the Mii maker of %s will not open. Put a cartridge image (.xci) of any game, or a dump of your console\'s '
        'firmware, into Downloads and build again (only this part is added then).' % game.short)
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    games.add_option(ap)
    ap.add_argument('--build')
    ap.add_argument('given', nargs='*')
    a = ap.parse_args()
    game = games.get(a.game)
    get(game, a.build or game.build_dir(), [p for p in a.given if p and os.path.exists(p)])


if __name__ == '__main__':
    main()
