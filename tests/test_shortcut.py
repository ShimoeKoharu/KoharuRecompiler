"""scripts/linux/shortcut.sh and install_desktop.sh: names with spaces, $ and quotes; made and removed in a home of their own."""
import configparser
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LINUX = os.path.join(REPO, 'scripts', 'linux')
sys.path.insert(0, os.path.join(REPO, 'scripts'))
import games  # noqa: E402
import shortcuts  # noqa: E402


@unittest.skipUnless(sys.platform.startswith('linux'), 'Linux shortcuts')
class Shortcuts(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = os.path.join(os.path.realpath(tmp.name), 'a $home "x" 100%')
        self.repo = os.path.join(self.home, 'my game')
        for d in ['scripts/linux', 'assets/builder'] + [self.build(g) + '/work' for g in games.GAMES]:
            os.makedirs(os.path.join(self.repo, d))
        os.mkdir(os.path.join(self.home, 'Desktop'))
        for n in ('shortcut.sh', 'install_desktop.sh'):
            shutil.copy(os.path.join(LINUX, n), os.path.join(self.repo, 'scripts', 'linux', n))
        for n in ('games.py', 'build_location.py'):
            shutil.copy(os.path.join(REPO, 'scripts', n), os.path.join(self.repo, 'scripts', n))
        for native in [os.path.join(self.repo, self.build(g), 'work', 'tomodachi_native') for g in games.GAMES] + [os.path.join(self.repo, 'play.sh')]:
            open(native, 'w').close()
            os.chmod(native, 0o755)
        with open(os.path.join(self.repo, 'assets', 'builder', '256.png'), 'w') as f:
            f.write('picture')
        self.data = os.path.join(self.home, 'data')
        self.files = self.files_of(games.get('tomodachi'))

    @staticmethod
    def build(g):
        return 'build-linux' + ('' if g.id == games.DEFAULT else '-' + g.id)

    def files_of(self, g):
        return [os.path.join(self.repo, g.short + '.desktop'), os.path.join(self.home, 'Desktop', g.short + '.desktop'),
                os.path.join(self.data, 'applications', g.app_id() + '.desktop')]

    def launcher(self, g):
        with open(os.path.join(self.data, 'tomodachi-recomp' if g.id == games.DEFAULT else 'koharu-recompiler/' + g.id, 'launch.sh')) as f:
            return f.read()

    def run_it(self, *args):
        env = {'PATH': os.environ['PATH'], 'HOME': self.home, 'XDG_DATA_HOME': self.data, 'XDG_CONFIG_HOME': os.path.join(self.home, 'cfg')}
        subprocess.run([os.path.join(self.repo, 'scripts', 'linux', 'install_desktop.sh')] + list(args), env=env, check=True, capture_output=True)
        return [os.path.exists(p) for p in self.files]

    def test_made_with_the_picture_and_removed(self):
        self.assertEqual(self.run_it(), [True] * 3)
        for p in self.files:
            c = configparser.ConfigParser(interpolation=None, strict=True)
            c.optionxform = str
            c.read(p)
            icon = c['Desktop Entry']['Icon']
            self.assertEqual(icon, os.path.join(self.repo, 'assets', 'builder', '256.png'))
            self.assertTrue(os.path.isfile(icon))
            self.assertTrue(os.access(p, os.X_OK))
        self.assertEqual(c['Desktop Entry']['StartupWMClass'], 'tomodachi-recomp')
        self.assertEqual(self.run_it('--remove'), [False] * 3)

    def test_folder_only(self):
        self.assertEqual(self.run_it('--folder-only'), [True, False, False])

    def test_every_game(self):
        for g in games.GAMES:
            self.run_it('--game', g.id)
        for g in games.GAMES:
            for p in self.files_of(g):
                c = configparser.ConfigParser(interpolation=None, strict=True)
                c.optionxform = str
                self.assertEqual(c.read(p), [p])
                self.assertEqual((c['Desktop Entry']['Name'], c['Desktop Entry']['Comment']), (g.short, g.name + ', native Linux build'))
            self.assertEqual(c['Desktop Entry']['StartupWMClass'], g.app_id())
            self.assertIn('"%s/play.sh"%s "$@"' % (self.repo, '' if g.id == games.DEFAULT else ' --game ' + g.id), self.launcher(g))
        self.run_it('--remove', '--game', 'miitopia')
        for g in games.GAMES:
            self.assertEqual([os.path.exists(p) for p in self.files_of(g)], [g.id != 'miitopia'] * 3)

    def test_moved(self):
        tomo, mii, rpg = (games.get(i) for i in ('tomodachi', 'miitopia', 'smrpg'))
        self.run_it()
        self.run_it('--game', 'miitopia')
        self.run_it('--game', 'smrpg', '--folder-only')
        os.remove(self.files_of(mii)[1])                       # not wanted on the desktop: it does not come back
        before = self.launcher(mii)
        self.run_it('--moved')
        self.assertEqual(self.launcher(mii), before)           # nothing moved
        old, self.repo = self.repo, os.path.join(self.home, 'other place', 'games')
        os.mkdir(os.path.dirname(self.repo))
        os.rename(old, self.repo)
        self.run_it('--moved')
        for g, there in ((tomo, [True] * 3), (mii, [True, False, True]), (rpg, [True, False, False]), (games.get('sm3dw'), [False] * 3)):
            self.assertEqual([os.path.exists(p) for p in self.files_of(g)], there, g.id)
            if any(there):
                self.assertIn('"%s/play.sh"' % self.repo, self.launcher(g))
                for p in [p for p in self.files_of(g) if os.path.exists(p)]:
                    with open(p) as f:
                        self.assertNotIn('my game', f.read())

    def test_moved_with_a_build_gone(self):
        self.run_it()
        self.run_it('--game', 'smrpg')
        old, self.repo = self.repo, os.path.join(self.home, 'new')
        os.rename(old, self.repo)
        shutil.rmtree(os.path.join(self.repo, 'build-linux'))
        self.run_it('--moved')
        self.assertIn(self.repo + '/play.sh', self.launcher(games.get('smrpg')))

    @unittest.skipUnless(shutil.which('gio'), 'gio starts it')
    def test_it_starts_the_program(self):
        home = os.path.join(os.path.dirname(self.home), 'a $home "x"')         # no %: GLib itself refuses it in a program's path
        os.mkdir(home)
        prog, out = os.path.join(home, 'run me.sh'), os.path.join(home, 'ran')
        with open(prog, 'w') as f:
            f.write('#!/bin/sh\ntouch "$(dirname "$0")/ran"\n')
        os.chmod(prog, 0o755)
        entry = os.path.join(home, 't.desktop')
        subprocess.run([os.path.join(LINUX, 'shortcut.sh'), entry, 'T', 'c', prog, 'x'], check=True)
        subprocess.run(['gio', 'launch', entry], check=True, capture_output=True)
        for _ in range(100):
            if os.path.exists(out):
                break
            time.sleep(0.02)
        self.assertTrue(os.path.exists(out))


class Windows(unittest.TestCase):
    """scripts/shortcuts.py: what would be made, and when it is made again."""
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.repo = os.path.join(tmp.name, 'repo')
        os.makedirs(os.path.join(self.repo, 'scripts'))
        open(os.path.join(self.repo, 'scripts', 'run.py'), 'w').close()

    def test_plan(self):
        for g in games.GAMES:
            p = shortcuts.plan(self.repo, g)
            first = g.id == games.DEFAULT
            self.assertEqual([(i['dir'], i['name']) for i in p][:2], [('@desktop', g.short + '.lnk'), ('@programs', g.short + '.lnk')])
            self.assertEqual(len(p), 3 if first else 2)
            self.assertEqual(p[0]['args'], '' if first else '"%s" --game %s' % (os.path.join(self.repo, 'scripts', 'run.py'), g.id))
            self.assertFalse(set(p[0]['name']) & set('<>:"/\\|?*'))

    def test_moved(self):
        made = []
        with mock.patch.object(shortcuts, 'create_all', lambda repo, g: made.append((repo, g.id))):
            self.assertEqual(shortcuts.moved(self.repo), [])
            shortcuts.remember(self.repo, 'smrpg')
            shortcuts.remember(self.repo, 'tomodachi')
            self.assertEqual(shortcuts.moved(self.repo), [])
            new = self.repo + ' 2'
            shutil.copytree(self.repo, new)
            self.assertEqual(shortcuts.moved(new), [])             # a copy: the first one keeps its shortcuts
            shutil.rmtree(self.repo)
            self.assertEqual(shortcuts.moved(new), ['smrpg', 'tomodachi'])
            self.assertEqual(made, [(new, 'smrpg'), (new, 'tomodachi')])


if __name__ == '__main__':
    unittest.main()
