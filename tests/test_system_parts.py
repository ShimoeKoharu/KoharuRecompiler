"""scripts/system_parts.py and tools/extract/sysdata.py: the console's Mii parts, from files the player has."""
import os
import struct
import sys
import tempfile
import unittest
from unittest import mock

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'scripts'))
sys.path.insert(0, os.path.join(REPO, 'tools', 'extract'))
import games  # noqa: E402
import system_parts as sp  # noqa: E402

MII = 0x0100000000000802
MIITOPIA = games.get('miitopia')


def touch(*parts):
    p = os.path.join(*parts)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'wb').close()
    return p


class Parts(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.dir, self.said = t.name, []

    def get(self, extract, look=lambda given: ['a.xci', 'b.xci'], game=MIITOPIA):
        fake = mock.Mock(extract=extract)
        with mock.patch.dict(sys.modules, sysdata=fake):
            return sp.get(game, self.dir, [], self.said.append, look)

    def test_only_a_game_that_asks_is_looked_for(self):
        self.assertEqual(MIITOPIA.system_titles, (MII,))
        self.assertTrue(self.get(self.fail, self.fail, games.get('tomodachi')))
        self.assertEqual(self.said, [])

    def test_there_already(self):
        os.makedirs(os.path.join(self.dir, 'sysdata', '%016x' % MII))
        self.assertTrue(self.get(self.fail, self.fail))

    def test_a_broken_file_does_not_stop_the_next(self):
        def extract(src, ids, out, say):
            if src == ['a.xci']:
                raise ValueError('damaged')
            os.makedirs(os.path.join(out, '%016x' % ids[0]))
        self.assertTrue(self.get(extract))
        self.assertIn('damaged', ' '.join(self.said))
        self.assertIn('b.xci', self.said[-1])

    def test_without_keys_or_parts_the_build_goes_on_and_says_it(self):
        def extract(*a):
            raise SystemExit('no prod.keys')
        self.assertFalse(self.get(extract))
        self.assertIn('NOT FOUND', self.said[-1])
        self.assertIn('.xci', self.said[-1])

    def test_a_cartridge_in_the_folder_next_door_is_found(self):
        mine = touch(self.dir, 'x', 'Games', 'Miitopia', 'Base', 'game.nsp')
        other = touch(self.dir, 'x', 'Games', 'Another game', 'Cart.XCI')
        touch(self.dir, 'x', 'Games', 'Another game', 'romfs', 'not.xci')
        with mock.patch.dict(os.environ, HOME=os.path.join(self.dir, 'home'), USERPROFILE=os.path.join(self.dir, 'home')):
            self.assertEqual(sp.cartridges(sp.places([mine])), [other])


class Sysdata(unittest.TestCase):
    def setUp(self):
        try:
            import sysdata
        except ImportError as e:
            self.skipTest(str(e))
        self.s = sysdata
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.dir = t.name

    def nca(self, files):
        return mock.Mock(type=self.s.DATA, sections=[{'type': 0}], files=lambda sec: [(n, 0, len(b)) for n, b in files],
                         read=lambda sec, o, n: dict((len(b), b) for _, b in files)[n])

    def test_files_are_written_and_the_folder_appears_at_the_end(self):
        out = os.path.join(self.dir, 'title')
        self.assertEqual(self.s.write(self.nca([('sub/a.dat', b'abc'), ('b.dat', b'de')]), out), 2)
        with open(os.path.join(out, 'sub', 'a.dat'), 'rb') as f:
            self.assertEqual(f.read(), b'abc')
        self.assertEqual(os.listdir(self.dir), ['title'])

    def test_a_name_that_leaves_the_folder_is_refused(self):
        with self.assertRaises(ValueError):
            self.s.write(self.nca([('../../evil', b'x')]), os.path.join(self.dir, 'title'))
        self.assertFalse(os.path.exists(os.path.join(self.dir, 'title')))

    def test_files_without_a_system_in_them(self):
        p = os.path.join(self.dir, 'game.nsp')
        with open(p, 'wb') as f:
            f.write(b'PFS0' + struct.pack('<III', 0, 0, 0) + bytes(0x200))
        self.assertEqual(list(self.s.ncas(p)), [])
        self.assertEqual(self.s.extract([p], [MII], self.dir), [MII])


if __name__ == '__main__':
    unittest.main()
