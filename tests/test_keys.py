"""tools/extract/romfs_extract.py: where keys are looked for, and what is said when one is missing. No game files needed."""
import os
import sys
import tempfile
import unittest
from unittest import mock

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'tools', 'extract'))
import romfs_extract as rx  # noqa: E402


class Keys(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = tmp.name
        env = mock.patch.dict(os.environ, {'HOME': self.home, 'USERPROFILE': self.home})
        env.start()
        self.addCleanup(env.stop)
        for name in ('SSBU_PROD_KEYS', 'SSBU_TITLE_KEYS', 'APPDATA', 'LOCALAPPDATA'):
            os.environ.pop(name, None)

    def put(self, *parts):
        path = os.path.join(self.home, *parts)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'w') as f:
            f.write('header_key = 00\n')
        return path

    def test_linux_emulator_folder_is_searched(self):
        path = self.put('.local', 'share', 'eden', 'keys', 'prod.keys')
        self.assertIn(path, list(rx._key_files('prod.keys')))
        self.assertEqual(rx.load_keys('prod.keys')[1], path)

    def test_ryujinx_on_linux_is_searched(self):
        path = self.put('.config', 'Ryujinx', 'system', 'prod.keys')
        self.assertEqual(rx.load_keys('prod.keys')[1], path)

    def test_switch_folder_wins_over_emulators(self):
        self.put('.local', 'share', 'eden', 'keys', 'prod.keys')
        path = self.put('.switch', 'prod.keys')
        self.assertEqual(rx.load_keys('prod.keys')[1], path)

    def test_eden_wins_over_an_old_yuzu(self):
        self.put('.local', 'share', 'yuzu', 'keys', 'prod.keys')
        path = self.put('.local', 'share', 'eden', 'keys', 'prod.keys')
        self.assertEqual(rx.load_keys('prod.keys')[1], path)

    def test_env_file_comes_first(self):
        os.environ['SSBU_PROD_KEYS'] = '/x/prod.keys'
        self.assertEqual(next(iter(rx._key_files('prod.keys'))), '/x/prod.keys')

    def test_missing_generation_is_named_without_values(self):
        with mock.patch.dict(rx.KEYS, {'header_key': b'\xab' * 32}, clear=True):
            with self.assertRaises(SystemExit) as e:
                rx.require_key('titlekek_15')
        self.assertIn('titlekek_15', str(e.exception))
        self.assertNotIn('abab', str(e.exception))

    def test_wrong_header_key_is_explained(self):
        class Package:
            files = {'a.nca': (0, 0xC00)}

            def read(self, name, offset, size):
                return b'\x11' * size

            def program_nca(self):
                return 'a.nca'
        with mock.patch.dict(rx.KEYS, {'header_key': b'\xab' * 16 + b'\xcd' * 16}, clear=True):
            with self.assertRaisesRegex(SystemExit, 'header_key'):
                rx.Nca(Package())


if __name__ == '__main__':
    unittest.main()
