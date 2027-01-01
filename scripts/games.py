#!/usr/bin/env python3
"""The games this program knows. Everything that differs from game to game for the scripts is in this one file: which files are
which game, where its build and its saves go, and how far its port is. (What differs for the runtime itself is in runtime/: the
fixed addresses of Tomodachi Life are used only when main's code has the size of one of its builds.)

    python scripts/games.py                      the list
    python scripts/games.py --which <title id>   the game a title id belongs to
    python scripts/games.py --field <game> <name>   one value, for shell scripts (build, data, name)

To add a game: add its entry to GAMES, then see docs/NEW_GAME.md. Only the standard library is used."""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import build_location  # noqa: E402

LINUX = sys.platform.startswith('linux')
DEFAULT = 'tomodachi'
# how far a port is: playable = from start to end; starts = it runs but is not playable; early = it does not get to a picture
PLAYABLE, STARTS, EARLY = 'playable', 'starts', 'early'


class Game:
    def __init__(self, id, name, short, title_id, builds, sdk_sizes, romfs, status, note, update='', update_version=0, need_gb=15,
                 system_titles=()):
        self.id, self.name, self.short = id, name, short
        self.base_id, self.update_id = title_id, title_id + 0x800       # (an update's id is the game's + 0x800)
        self.builds = builds                  # size of main's code -> version: how a dump's version is told
        self.sdk_sizes = sdk_sizes            # sizes of the sdk module's code in those builds
        self.romfs = romfs                    # folders every RomFS of the game has (a dump cut short lacks some)
        self.status, self.note = status, note # note: one plain sentence for the window
        self.update, self.update_version = update, update_version       # the newest update known: its name, and the number in its file name
        self.need_gb = need_gb
        self.system_titles = system_titles    # data of the console's own system it reads (scripts/system_parts.py gets it)

    @property
    def playable(self):
        return self.status == PLAYABLE

    def build_dir(self, linux=LINUX):
        """Tomodachi Life keeps the folder it always had; every other game has one beside it, named after it."""
        base = os.path.join(REPO, 'build-linux') if linux else build_location.get()
        return base if self.id == DEFAULT else base.rstrip('/\\') + '-' + self.id

    def data_dir(self):
        """Linux: the saves and the log of the last start (Windows keeps them in the build folder)."""
        share = os.environ.get('XDG_DATA_HOME') or os.path.expanduser('~/.local/share')
        return os.path.join(share, 'tomodachi-recomp') if self.id == DEFAULT else os.path.join(share, 'koharu-recompiler', self.id)

    def app_id(self):
        return 'tomodachi-recomp' if self.id == DEFAULT else 'koharu-' + self.id

    def kind(self, title_id):
        return {self.base_id: 'base', self.update_id: 'update'}.get(title_id, 'other')


GAMES = [
    Game('tomodachi', 'Tomodachi Life: Living the Dream', 'Tomodachi Life', 0x010051F0207B2000,
         {0x25ce6a0: '1.0.0', 0x256d250: '1.0.4'}, {0x661ff0}, ('Layout', 'Mii', 'Pack'),
         PLAYABLE, 'Playable.', '1.0.4', 262144),
    Game('miitopia', 'Miitopia', 'Miitopia', 0x01003DA010E8A000,
         {0xcaf9e0: '1.0.3'}, {0x588850}, ('cmn',),
         STARTS, 'Plays from the start, with its Mii maker, to the first world map. Not tried further.', '1.0.3', 196608, 10,
         system_titles=(0x0100000000000802,)),
    Game('smrpg', 'Super Mario RPG', 'Super Mario RPG', 0x0100BC0018138000,
         {0x2323df8: '1.0.1'}, {0x5dc540}, ('Data',),
         STARTS, 'Plays: the opening film, the first rooms, a battle and saving. Not tried further.', '1.0.1', 65536, 20),
    Game('sm3dw', 'Super Mario 3D World + Bowser\'s Fury', 'Super Mario 3D World', 0x010028600EBDA000,
         {0x9c4a90: '1.2.2'}, {0x582540}, ('ObjectData', 'StageData', 'SystemData'),
         STARTS, 'Plays: the first level of 3D World and the start of Bowser\'s Fury. Not tried further.', '1.2.2', 262144, 10),
]
BY_ID = {g.id: g for g in GAMES}


def get(id=None):
    """The game called id; without one KOHARU_GAME, else Tomodachi Life (every command line from before there was a choice)."""
    id = id or os.environ.get('KOHARU_GAME') or DEFAULT
    if id not in BY_ID:
        raise SystemExit('unknown game %r (games: %s)' % (id, ' '.join(BY_ID)))
    return BY_ID[id]


def of_title(title_id):
    """The game a title id (the game's own or its update's) belongs to, or None."""
    return next((g for g in GAMES if title_id in (g.base_id, g.update_id)), None)


def add_option(ap):
    ap.add_argument('--game', choices=list(BY_ID), default=None, help='which game (default: %s)' % DEFAULT)


def main(argv):
    if argv[:1] == ['--which'] and len(argv) == 2:
        g = of_title(int(argv[1], 16))
        print(g.id if g else '')
        return 0 if g else 1
    if argv[:1] == ['--field'] and len(argv) == 3:
        g = get(argv[1])
        print({'build': g.build_dir, 'data': g.data_dir, 'name': lambda: g.name, 'short': lambda: g.short, 'app': g.app_id}[argv[2]]())
        return 0
    if argv:
        print(__doc__)
        return 2
    for g in GAMES:
        print('%-10s %016X  %-9s %s' % (g.id, g.base_id, g.status, g.name))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
