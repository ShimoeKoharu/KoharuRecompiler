"""scripts/run.py on Linux: the program runs as "Koharu: <game>" and takes run.py's place."""
import json
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPTS = os.path.join(os.path.dirname(HERE), 'scripts')
sys.path.insert(0, SCRIPTS)
import games  # noqa: E402
import run  # noqa: E402


@unittest.skipUnless(sys.platform.startswith('linux'), 'Linux only')
class NamedProgram(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.build = self.tmp.name
        self.work = os.path.join(self.build, 'work')
        os.makedirs(self.work)
        self.program('#!/bin/sh\necho "$$|$0|$PWD|$KOHARU_GAME_NAME"\nexit 7\n')

    def program(self, text):
        exe = os.path.join(self.work, 'tomodachi_native')
        if os.path.exists(exe):
            os.remove(exe)                     # as the linker does: a new file
        with open(exe, 'w') as f:
            f.write(text)
        os.chmod(exe, 0o755)
        return exe

    def test_name_of_every_game(self):
        for g in games.GAMES:
            p = run.named_program(self.work, g)
            self.assertEqual(os.path.basename(p), 'Koharu: ' + g.name)
            self.assertTrue(os.path.samefile(p, os.path.join(self.work, 'tomodachi_native')))

    def test_a_new_build_is_what_starts(self):
        g = games.get('miitopia')
        run.named_program(self.work, g)
        exe = self.program('#!/bin/sh\necho new\n')
        self.assertTrue(os.path.samefile(run.named_program(self.work, g), exe))

    def test_game_takes_the_place_of_run_py(self):
        for f in ('tomodachi_game.so', 'ssbu_glslang.so'):
            open(os.path.join(self.work, f), 'w').close()
        with open(os.path.join(self.build, 'state.json'), 'w') as f:
            json.dump({'dump': {'romfs': self.build}, 'game_version': '1.0.3'}, f)
        p = subprocess.Popen([sys.executable, os.path.join(SCRIPTS, 'run.py'), '--game', 'miitopia', '--build', self.build,
                              '--userdata', os.path.join(self.build, 'ud'), '--seconds', '1'], stdout=subprocess.PIPE, text=True)
        out = p.communicate(timeout=60)[0].strip().splitlines()[-1].split('|')
        self.assertEqual(p.returncode, 7)
        self.assertEqual(int(out[0]), p.pid)
        self.assertEqual(os.path.basename(out[1]), 'Koharu: Miitopia')
        self.assertEqual(os.path.realpath(out[2]), os.path.realpath(self.work))
        self.assertEqual(out[3], 'Miitopia')


if __name__ == '__main__':
    unittest.main()
