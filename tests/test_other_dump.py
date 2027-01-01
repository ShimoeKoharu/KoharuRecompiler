"""scripts/setup.py: a build made from other game files is made again, also when the first try stopped half-way."""
import os
import sys
import tempfile
import types
import unittest
from unittest import mock

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'scripts'))
import setup  # noqa: E402


class OtherDump(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = tmp.name
        self.bin = os.path.join(self.dir, 'binaries', '1.0.0')
        self.write(os.path.join(self.bin, 'main'), b'old')
        self.done = {s: {'secs': 1} for s in setup.STEPS}

    def write(self, path, data):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'wb') as f:
            f.write(data)

    def run_with(self, main):
        exefs = os.path.join(self.dir, 'dump', 'exefs')
        self.write(os.path.join(exefs, 'main'), main)
        setup.forget_other_dump(types.SimpleNamespace(state={'done': self.done, 'dump': {'exefs': exefs}}, bin=self.bin))
        return [s for s in setup.STEPS if s in self.done]

    def test_same_game_keeps_its_steps(self):
        self.assertEqual(self.run_with(b'old'), setup.STEPS)

    def test_other_game_starts_again_from_the_conversion(self):
        self.assertEqual(self.run_with(b'new'), ['deps', 'stage'])
        self.assertEqual(self.run_with(b'new'), ['deps', 'stage'])

    def test_missing_conversion_starts_again(self):
        os.remove(os.path.join(self.bin, 'main'))
        self.assertEqual(self.run_with(b'old'), ['deps', 'stage'])


class NewSources(unittest.TestCase):
    """Files of a newer version put over an older copy by hand (git pull, an unpacked zip): the steps that read them run again."""
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.repo, self.cx = os.path.join(tmp.name, 'repo'), types.SimpleNamespace(state={}, work=os.path.join(tmp.name, 'work'))
        for f in ('runtime/tomo.c', 'tools/lifter/recomp.py', 'tools/lifter/build.py', 'tools/lifter/sdklift_roots.txt'):
            self.write(f, 'old')
        self.stage()

    def write(self, rel, text):
        path = os.path.join(self.repo, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write(text)

    def stage(self):
        with mock.patch.object(setup, 'REPO', self.repo), mock.patch.object(setup, 'say', lambda *a: None):
            setup.step_stage(self.cx)

    def left(self, *changed):
        self.cx.state['done'] = {s: {'secs': 1} for s in setup.STEPS}
        for f in changed:
            self.write(f, 'new')
        self.stage()
        return [s for s in setup.STEPS if s in self.cx.state['done']]

    def test_steps(self):
        self.assertEqual(self.left(), setup.STEPS)
        self.assertEqual(self.left('runtime/tomo.c'), ['deps', 'stage', 'convert', 'tables', 'lift', 'sdk'])
        self.assertEqual(self.left('tools/lifter/sdklift_roots.txt'), ['deps', 'stage', 'convert', 'tables', 'lift'])
        self.assertEqual(self.left('tools/lifter/recomp.py', 'tools/lifter/build.py'), ['deps', 'stage', 'convert'])


if __name__ == '__main__':
    unittest.main()
