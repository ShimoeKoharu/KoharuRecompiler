"""scripts/linux/shortcut.sh and install_desktop.sh: names with spaces, $ and quotes; made and removed in a home of their own."""
import configparser
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LINUX = os.path.join(REPO, 'scripts', 'linux')


@unittest.skipUnless(sys.platform.startswith('linux'), 'Linux shortcuts')
class Shortcuts(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = os.path.join(os.path.realpath(tmp.name), 'a $home "x" 100%')
        self.repo = os.path.join(self.home, 'my game')
        for d in ('scripts/linux', 'assets/builder', 'build-linux/work'):
            os.makedirs(os.path.join(self.repo, d))
        os.mkdir(os.path.join(self.home, 'Desktop'))
        for n in ('shortcut.sh', 'install_desktop.sh'):
            shutil.copy(os.path.join(LINUX, n), os.path.join(self.repo, 'scripts', 'linux', n))
        native = os.path.join(self.repo, 'build-linux', 'work', 'tomodachi_native')
        open(native, 'w').close()
        os.chmod(native, 0o755)
        with open(os.path.join(self.repo, 'assets', 'builder', '256.png'), 'w') as f:
            f.write('picture')
        self.data = os.path.join(self.home, 'data')
        self.files = [os.path.join(self.repo, 'Tomodachi Life.desktop'), os.path.join(self.home, 'Desktop', 'Tomodachi Life.desktop'),
                      os.path.join(self.data, 'applications', 'tomodachi-recomp.desktop')]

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


if __name__ == '__main__':
    unittest.main()
