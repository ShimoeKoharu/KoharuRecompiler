"""scripts/linux/install.sh: which files it would use (--print-plan changes nothing). No game files needed."""
import os
import subprocess
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INSTALL = os.path.join(REPO, 'scripts', 'linux', 'install.sh')
BASE, UPDATE = 'Game [0100][v0].xci', 'Game [0100][v262144][1.0.4][UPD].nsp'


class InstallArguments(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = os.path.realpath(tmp.name)
        for name in (BASE, UPDATE):
            open(os.path.join(self.dir, name), 'w').close()
        os.makedirs(os.path.join(self.dir, 'my dump', 'exefs'))
        os.makedirs(os.path.join(self.dir, 'my dump', 'romfs'))

    def path(self, name):
        return os.path.join(self.dir, name)

    def plan(self, *args):
        return subprocess.run([INSTALL] + list(args) + ['--print-plan'], cwd=self.dir, capture_output=True, text=True)

    def test_packages_with_spaces_and_brackets(self):
        r = self.plan(BASE, UPDATE)
        self.assertEqual(r.stdout.splitlines(), ['base=' + self.path(BASE), 'update=' + self.path(UPDATE)])

    def test_base_alone(self):
        self.assertEqual(self.plan(BASE).stdout.splitlines(), ['base=' + self.path(BASE)])

    def test_dump_folder_still_works(self):
        self.assertEqual(self.plan('my dump').stdout.splitlines(), ['dump=' + self.path('my dump')])

    def test_options_may_come_first(self):
        self.assertEqual(self.plan('--no-system', BASE).stdout.splitlines(), ['base=' + self.path(BASE)])

    def test_missing_file_is_an_error(self):
        r = self.plan('nope.xci')
        self.assertEqual(r.returncode, 2)
        self.assertIn('nope.xci', r.stderr)

    def test_folder_plus_file_is_an_error(self):
        self.assertEqual(self.plan('my dump', UPDATE).returncode, 2)

    def test_folder_without_a_game_is_an_error(self):
        os.makedirs(self.path('empty'))
        r = self.plan('empty')
        self.assertEqual(r.returncode, 2)
        self.assertIn('exefs', r.stderr)

    def test_unknown_option_is_an_error(self):
        self.assertEqual(self.plan(BASE, '--no-sytem').returncode, 2)

    def test_nothing_given_shows_the_usage(self):
        r = self.plan()
        self.assertEqual(r.returncode, 2)
        self.assertIn('install.sh', r.stdout + r.stderr)
        self.assertNotIn('set -euo', r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
