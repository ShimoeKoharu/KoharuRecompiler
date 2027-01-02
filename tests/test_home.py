"""scripts/games.py: the player's own folder, and saves and settings of older versions brought into it."""
import os
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = os.path.join(os.path.dirname(HERE), 'scripts')
sys.path.insert(0, SCRIPTS)
import games  # noqa: E402


def put(path, text='x', at=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        f.write(text)
    if at:
        os.utime(path, (at, at))


def read(path):
    with open(path) as f:
        return f.read()


class Home(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.t = tmp.name
        self.home = os.path.join(self.t, 'share', 'koharu')
        for p in (mock.patch.dict(os.environ, {'KOHARU_HOME': self.home, 'XDG_DATA_HOME': os.path.join(self.t, 'share')}),
                  mock.patch.object(games.Game, 'build_dir', lambda g, linux=None: os.path.join(self.t, 'build-' + g.id))):
            p.start()
            self.addCleanup(p.stop)
        self.g = games.get('smrpg')

    def test_a_first_start_has_nothing_to_bring(self):
        self.assertEqual(self.g.adopt(), [])
        e = self.g.env()
        self.assertEqual(e['SSBU_USERDATA'], os.path.join(self.home, 'Super Mario RPG', 'userdata'))
        self.assertEqual(e['SSBU_GRAPHICS_CONFIG'], os.path.join(self.home, 'graphics.ini'))
        self.assertEqual(e['SSBU_CONFIG'], os.path.join(self.home, 'Super Mario RPG', 'controllers.ini'))

    def test_every_game_shares_the_settings_and_nothing_else(self):
        es = [g.env() for g in games.GAMES]
        self.assertEqual(len({e['SSBU_GRAPHICS_CONFIG'] for e in es}), 1)
        for k in ('SSBU_USERDATA', 'SSBU_CONFIG', 'KOHARU_SHOTS'):
            self.assertEqual(len({e[k] for e in es}), len(games.GAMES))

    def test_old_saves_and_settings_come_over_once(self):
        old = os.path.join(self.g.old_data(), 'userdata')
        put(os.path.join(old, 'save', 'a.sav'), 'mine')
        put(os.path.join(games.get('miitopia').build_dir(), 'config', 'graphics.ini'), 'older', 1000)
        put(os.path.join(self.g.build_dir(), 'config', 'graphics.ini'), 'newest', 2000)
        put(os.path.join(self.g.build_dir(), 'config', 'controllers.ini'), 'keys')
        self.g.adopt()
        self.assertFalse(os.path.exists(old))
        self.assertEqual(read(os.path.join(self.g.userdata(), 'save', 'a.sav')), 'mine')
        self.assertEqual(read(games.settings()), 'newest')
        self.assertEqual(read(self.g.env()['SSBU_CONFIG']), 'keys')
        put(os.path.join(old, 'save', 'a.sav'), 'another')          # (an older version was started again)
        put(games.settings(), 'changed')
        self.g.adopt()
        self.assertEqual(read(os.path.join(self.g.userdata(), 'save', 'a.sav')), 'mine')
        self.assertEqual(read(games.settings()), 'changed')
        self.assertEqual(read(os.path.join(old, 'save', 'a.sav')), 'another')

    def test_tomodachi_keeps_the_settings_only_it_has(self):
        put(os.path.join(games.get('tomodachi').build_dir(), 'config', 'graphics.ini'), 'mouse = on\nvsync = off\nfast_menus = on\n', 1000)
        put(os.path.join(self.g.build_dir(), 'config', 'graphics.ini'), '; mouse = x\nmouse = off\nvsync = on\n', 2000)
        self.g.adopt()
        self.assertEqual(read(games.settings()), '; mouse = x\nmouse = on\nvsync = on\nfast_menus = on\n')

    def test_from_another_drive_it_is_copied_and_the_old_one_kept(self):
        old = os.path.join(self.g.old_data(), 'userdata')
        put(os.path.join(old, 'save', 'a.sav'), 'mine')
        real = os.rename

        def rename(a, b):
            if a == old and not b.endswith('-old'):
                raise OSError(18, 'another drive')
            real(a, b)
        with mock.patch('os.rename', rename):
            self.g.adopt()
        self.assertEqual(read(os.path.join(self.g.userdata(), 'save', 'a.sav')), 'mine')
        self.assertEqual(read(os.path.join(old + '-old', 'save', 'a.sav')), 'mine')

    def test_saves_that_cannot_come_over_stay_in_use(self):
        old = os.path.join(self.g.old_data(), 'userdata')
        put(os.path.join(old, 'save', 'a.sav'), 'mine')
        with mock.patch('os.rename', side_effect=OSError(13, 'in use')), mock.patch('shutil.copytree', side_effect=OSError(13, 'in use')):
            self.g.adopt()
        self.assertEqual(self.g.userdata(), old)
        self.assertEqual(self.g.env()['SSBU_USERDATA'], old)

    def test_command_line(self):
        out = subprocess.run([sys.executable, os.path.join(SCRIPTS, 'games.py'), '--field', 'sm3dw', 'data'], capture_output=True, text=True, check=True).stdout
        self.assertEqual(out.strip(), os.path.join(self.home, 'Super Mario 3D World'))


if __name__ == '__main__':
    unittest.main()
