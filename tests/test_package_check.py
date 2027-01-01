"""tools/extract/package_check.py: damaged packages, other titles, and extractions that stop half-way. No game files needed."""
import hashlib
import os
import struct
import sys
import tempfile
import types
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'tools', 'extract'))
from package_check import finished_dir, nca_kind, need_space, title_kind, verify_nca  # noqa: E402


class FakePackage:
    def __init__(self, files):
        self.data = files
        self.files = {n: (0, len(d)) for n, d in files.items()}

    def read(self, name, offset, size):
        return self.data[name][offset:offset + size]


def fake_nca(program_id, rights_title=0, patch=False):
    header = bytearray(0xC00)
    header[0x210:0x218] = struct.pack('<Q', program_id)
    if rights_title:
        header[0x230:0x240] = struct.pack('>QQ', rights_title, 0x16)
    return types.SimpleNamespace(name='n.nca', header=bytes(header), sections=[{'type': 0, 'crypto': 4 if patch else 3}])


class Verify(unittest.TestCase):
    def test_good_nca_passes(self):
        data = b'x' * 5000
        name = hashlib.sha256(data).hexdigest()[:32] + '.nca'
        verify_nca(FakePackage({name: data}), name)

    def test_damaged_nca_is_refused(self):
        name = hashlib.sha256(b'x' * 5000).hexdigest()[:32] + '.nca'
        with self.assertRaisesRegex(SystemExit, 'damaged'):
            verify_nca(FakePackage({name: b'y' * 5000}), name)

    def test_cut_short_nca_is_refused(self):
        data = b'x' * 5000
        name = hashlib.sha256(data).hexdigest()[:32] + '.nca'
        package = FakePackage({name: data[:3000]})
        package.files[name] = (0, 5000)
        with self.assertRaisesRegex(SystemExit, 'damaged'):
            verify_nca(package, name)

    def test_renamed_loose_nca_is_accepted(self):
        verify_nca(FakePackage({'program.nca': b'x'}), 'program.nca')


class Titles(unittest.TestCase):
    def test_title_kind(self):
        self.assertEqual(title_kind(0x010051F0207B2000), 'base')
        self.assertEqual(title_kind(0x010051F0207B2800), 'update')
        self.assertEqual(title_kind(0x0100000000010000), 'other')

    def test_cartridge_base(self):
        self.assertEqual(nca_kind(fake_nca(0x010051F0207B2000)), 'base')

    def test_update_carries_the_games_program_id(self):
        self.assertEqual(nca_kind(fake_nca(0x010051F0207B2000, 0x010051F0207B2800, patch=True)), 'update')

    def test_update_without_a_ticket(self):
        self.assertEqual(nca_kind(fake_nca(0x010051F0207B2000, patch=True)), 'update')

    def test_another_game(self):
        self.assertEqual(nca_kind(fake_nca(0x0100000000010000)), 'other')


class Finished(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.final = os.path.join(tmp.name, 'my dump')

    def test_interrupted_extraction_leaves_no_final_folder(self):
        with self.assertRaises(KeyboardInterrupt):
            with finished_dir(self.final) as tmp:
                open(os.path.join(tmp, 'a'), 'w').close()
                raise KeyboardInterrupt
        self.assertFalse(os.path.exists(self.final))
        self.assertFalse(os.path.exists(self.final + '.partial'))

    def test_leftover_of_a_killed_run_is_not_kept(self):
        os.makedirs(self.final + '.partial')
        open(os.path.join(self.final + '.partial', 'old'), 'w').close()
        with finished_dir(self.final):
            pass
        self.assertEqual(os.listdir(self.final), [])

    def test_success_renames(self):
        with finished_dir(self.final) as tmp:
            open(os.path.join(tmp, 'a'), 'w').close()
        self.assertTrue(os.path.isfile(os.path.join(self.final, 'a')))

    def test_existing_dump_is_not_replaced(self):
        os.makedirs(self.final)
        with self.assertRaisesRegex(SystemExit, 'already exists'):
            with finished_dir(self.final):
                pass

    def test_too_little_space(self):
        with self.assertRaisesRegex(SystemExit, 'free'):
            need_space(os.path.dirname(self.final), 1 << 60)
        need_space(os.path.dirname(self.final), 1)


if __name__ == '__main__':
    unittest.main()
