"""scripts/installer_core.py: what the installer window checks, starts and understands. No window, no game files."""
import os
import sys
import tempfile
import time
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'scripts'))
import installer_core as core  # noqa: E402


class Inputs(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.game, self.update, self.keys = (self.make(n) for n in ('My Game [v0].xci', 'Update.nsp', 'prod.keys'))

    def make(self, name):
        path = os.path.join(self.dir, name)
        open(path, 'w').close()
        return path

    def check(self, **kw):
        return core.problem(core.Choice(**kw))

    def test_a_game_and_keys_are_enough(self):
        self.assertIsNone(self.check(game=self.game, keys=self.keys))
        self.assertIsNone(self.check(game=self.game, update=self.update, keys=self.keys))

    def test_what_is_missing_is_named_with_its_field(self):
        self.assertEqual(self.check(keys=self.keys)[0], 'game')
        self.assertEqual(self.check(game=self.game)[0], 'keys')
        self.assertEqual(self.check(game=self.game + 'x', keys=self.keys)[0], 'game')
        self.assertEqual(self.check(game=self.game, update=self.dir, keys=self.keys)[0], 'update')

    def test_a_wrong_kind_of_file(self):
        self.assertEqual(self.check(game=self.make('notes.txt'), keys=self.keys)[0], 'game')
        self.assertEqual(self.check(game=self.game, update=self.game, keys=self.keys)[0], 'update')

    def test_folder(self):
        self.assertEqual(self.check(kind='folder', folder=self.dir)[0], 'folder')
        for name in ('exefs', 'romfs'):
            os.mkdir(os.path.join(self.dir, name))
        self.assertIsNone(self.check(kind='folder', folder=self.dir))
        self.assertEqual(core.tidy_folder(os.path.join(self.dir, 'romfs')), self.dir)

    def test_keys_beside_the_game(self):
        for n in ('Game', 'Keys'):
            os.mkdir(os.path.join(self.dir, 'x' + n))
        game, keys = self.make('xGame/a.xci'), self.make('xKeys/prod.keys')
        self.assertEqual(core.keys_near(game), keys)
        os.mkdir(os.path.join(self.dir, 'xOld'))
        self.make('xOld/prod.keys')
        self.assertEqual(core.keys_near(game), '')         # two different ones: the player chooses

    def test_linux_command(self):
        c = core.Choice(game=self.game, update=self.update, keys=self.keys, light=True, shortcut=False)
        cmd, env = core.command(c, linux=True, cpus=12)
        self.assertTrue(cmd[0].endswith('install.sh'))
        self.assertEqual(cmd[1:], [self.game, self.update, '--yes', '--jobs=6', '--no-menu-entry'])
        self.assertEqual(env['SSBU_PROD_KEYS'], self.keys)

    def test_windows_command(self):
        c = core.Choice(game=self.game, keys=self.keys)
        cmd, env = core.command(c, linux=False, cpus=12)
        self.assertTrue(cmd[2].endswith('install.py'))
        for flag in ('--no-gui', '--progress-json', '--no-self-update'):
            self.assertIn(flag, cmd)
        self.assertEqual(cmd[cmd.index('--base') + 1], self.game)
        self.assertNotIn('--update', cmd)
        self.assertNotIn('--jobs', cmd)

    def test_an_unpacked_folder_needs_no_keys(self):
        c = core.Choice(kind='folder', folder=self.dir, keys=self.keys, game=self.game)
        cmd, env = core.command(c, linux=True, cpus=4)
        self.assertEqual(cmd[1:], [self.dir, '--yes'])
        self.assertNotIn('SSBU_PROD_KEYS', env)


class Progress(unittest.TestCase):
    def feed(self, *lines):
        p = core.Progress()
        for l in lines:
            p.line(l)
        return p

    def test_linux_run(self):
        p = self.feed('\x1b[1m==> SDL3 3.4.22: the system\'s\x1b[0m')
        self.assertEqual(p.stage, 0)
        p.line('base   XCI  program NCA abc.nca, title 010051f0207b2000')
        self.assertEqual(p.stage, 1)
        before = p.fraction()
        p.line('50.0%  900 MB/s   ')
        self.assertGreater(p.fraction(), before)
        p.line('[5/9] lift ...')
        self.assertEqual(p.stage, 2)
        p.line('[7/9] compile ...')
        self.assertEqual(p.stage, 3)
        p.part(0.5)
        half = p.fraction()
        self.assertTrue(0.3 < half < 0.7, half)
        p.line('[9/9] prepare ...')
        self.assertEqual(p.stage, 4)
        self.assertGreater(p.fraction(), half)
        p.finish()
        self.assertEqual((p.stage, p.fraction()), (5, 1.0))

    def test_windows_run(self):
        p = self.feed('##ssbu {"ev": "step", "id": "dump", "state": "start"}')
        self.assertEqual(p.stage, 1)
        p.line('##ssbu {"ev": "step", "id": "compile", "state": "start"}')
        p.line('##ssbu {"ev": "progress", "id": "compile", "done": 50, "total": 100}')
        self.assertEqual(p.stage, 3)
        p.line('##ssbu not json')
        p.line('##ssbu {"ev": "error", "msg": "No space.", "hint": "Free some.", "action": "msvc"}')
        self.assertEqual(p.reason(1), 'No space. Free some.')
        self.assertEqual(p.action, 'msvc')

    def test_never_goes_back(self):
        p = self.feed('[7/9] compile ...')
        f = p.fraction()
        p.line('==> deps/imgui: present')
        self.assertEqual((p.stage, p.fraction()), (3, f))

    def test_reasons(self):
        r = self.feed('checking x ...', 'x.nca inside the game file is damaged (changed data): dump it again.').reason(1)
        self.assertIn('damaged', r)
        r = self.feed('/home/me/My Games/a b.xci: this file cannot be read').reason(1)
        self.assertEqual(r, 'a b.xci: this file cannot be read')
        r = self.feed('FAILED at step link: no space', 'fix the problem and run the same command again: finished steps are skipped.').reason(1)
        self.assertEqual(r, 'no space')
        r = self.feed('Traceback (most recent call last):', '  File "x.py", line 1', 'KeyError: 5').reason(1)
        self.assertIn('details', r)
        self.assertIn('details', self.feed().reason(1))
        self.assertIn('password', self.feed(core.NEED_PACKAGES + 'clang', 'Error executing command as another user: Not authorized').reason(127))


class Output(unittest.TestCase):
    def test_lines_split_at_carriage_returns_and_colours_are_removed(self):
        s = core.Lines()
        self.assertEqual(s.feed(b'\r1.0%  5 MB/s\r2.0%'), ['1.0%  5 MB/s'])
        self.assertEqual(s.feed(b'  6 MB/s\n\x1b[1m==> done\x1b[0m\r\nlast'), ['2.0%  6 MB/s', '==> done'])
        self.assertEqual(s.rest(), ['last'])

    def test_a_letter_cut_in_half(self):
        s = core.Lines()
        data = 'Pokémon\n'.encode()
        self.assertEqual(s.feed(data[:4]) + s.feed(data[4:]), ['Pokémon'])

    @unittest.skipUnless(sys.platform.startswith('linux'), 'reads /proc')
    def test_stop_ends_the_children_too(self):
        # setsid: the build starts each compiler in a session of its own (tools/lifter build_opt.py)
        run = core.Run(['bash', '-c', "setsid sh -c 'echo $$; exec sleep 300' & wait"], {})
        pid = None
        while pid is None:
            for kind, value in run.poll(wait=1):
                if kind == 'line':
                    pid = int(value)
        run.stop()
        end, t0 = [], time.time()
        while not end and time.time() - t0 < 5:
            end = [v for k, v in run.poll(wait=0.1) if k == 'end']
        self.assertEqual(len(end), 1)
        while os.path.exists('/proc/%d' % pid) and time.time() - t0 < 5:      # the system clears it away a moment later
            time.sleep(0.01)
        self.assertFalse(os.path.exists('/proc/%d' % pid))


if __name__ == '__main__':
    unittest.main()
