"""The compact shader files (runtime/spz.h): builds and runs tests/spz_test.c, with the address checker where the compiler has it."""
import os
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))


class Spz(unittest.TestCase):
    def test_round_trip_and_broken_files(self):
        cc = next((c for c in ('cc', 'clang', 'gcc') if shutil.which(c)), None)
        if not cc:
            self.skipTest('no C compiler')
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, 'spz_test')
            base = [cc, '-O1', os.path.join(HERE, 'spz_test.c'), '-o', exe]
            if subprocess.run(base + ['-fsanitize=address,undefined'], capture_output=True).returncode:
                subprocess.run(base, check=True, capture_output=True)
            r = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
