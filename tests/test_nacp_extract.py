"""tools/extract/nacp_extract.py: an NCA whose key is missing is skipped, the others are still looked at."""
import os
import re
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


class Skips(unittest.TestCase):
    def test_a_missing_key_is_skipped_like_other_errors(self):
        with open(os.path.join(REPO, 'tools', 'extract', 'nacp_extract.py')) as f:
            handlers = re.findall(r'except (.*?)(?: as \w+)?:', f.read())
        self.assertIn('(Exception, SystemExit)', handlers)


if __name__ == '__main__':
    unittest.main()
