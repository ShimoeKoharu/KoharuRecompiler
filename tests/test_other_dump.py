"""scripts/setup.py: a build made from other game files is made again, also when the first try stopped half-way."""
import os
import sys
import tempfile
import types
import unittest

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


if __name__ == '__main__':
    unittest.main()
