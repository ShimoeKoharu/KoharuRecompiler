"""scripts/linux/smoke.py: what counts as a pass. No game files needed."""
import os
import struct
import sys
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, 'scripts', 'linux'))
from smoke import check_exit, check_log, check_picture  # noqa: E402

GOOD = ('nvn_vk: 1500 frames presented, 0 not presented (no surface area or a failed call), swapchain made again 0 times, '
        '0 Vulkan call failures, 0 validation messages (layer off), 0 calls of operations that are not implemented\n'
        'still running after 60 s with 40 guest thread(s) started: stopping here.\n')


def make_bmp(w, h, pixel, bits=24):
    size = bits // 8
    rows = b''.join(b''.join(bytes(pixel(x, y)) + b'\xff' * (size - 3) for x in range(w)).ljust((w * size + 3) & ~3, b'\0') for y in range(h))
    return b'BM' + struct.pack('<IHHI', 54 + len(rows), 0, 0, 54) + struct.pack('<IiiHHIIiiII', 40, w, -h, 1, bits, 0, len(rows), 0, 0, 0, 0) + rows


class Log(unittest.TestCase):
    def test_good_log(self):
        self.assertEqual(check_log(GOOD), [])

    def test_vulkan_failures_are_reported(self):
        self.assertTrue(any('Vulkan' in p for p in check_log(GOOD.replace('0 Vulkan call', '3 Vulkan call'))))

    def test_software_renderer_is_a_failure(self):
        self.assertTrue(any('llvmpipe' in p for p in check_log('nvn_vk: using device llvmpipe\n' + GOOD)))

    def test_software_renderer_only_listed_is_fine(self):
        self.assertEqual(check_log('nvn_vk: device 1: llvmpipe\nnvn_vk: using device AMD Radeon RX 9070 XT\n' + GOOD), [])

    def test_no_report_is_a_failure(self):
        self.assertTrue(check_log('stopped early'))

    def test_no_frames_is_a_failure(self):
        self.assertTrue(any('frames' in p for p in check_log(GOOD.replace('1500 frames', '0 frames'))))

    def test_mostly_not_presented_is_a_failure(self):
        self.assertTrue(any('not presented' in p for p in check_log(GOOD.replace('0 not presented', '900 not presented'))))

    def test_a_few_not_presented_are_fine(self):
        self.assertEqual(check_log(GOOD.replace('0 not presented', '3 not presented')), [])

    def test_crash_at_exit_is_a_failure(self):
        self.assertTrue(any('139' in p for p in check_exit(139)))
        self.assertTrue(check_exit(-11))
        self.assertEqual(check_exit(0), [])

    def test_early_end_is_a_failure(self):
        self.assertTrue(any('ended' in p for p in check_log(GOOD.split('still')[0])))


class Picture(unittest.TestCase):
    def test_black_and_varied_pictures(self):
        for bits in (24, 32):
            self.assertFalse(check_picture(make_bmp(8, 8, lambda x, y: (0, 0, 0), bits)))
            self.assertTrue(check_picture(make_bmp(8, 8, lambda x, y: (x * 30, y * 30, 90), bits)))

    def test_row_padding_is_not_a_colour(self):
        self.assertFalse(check_picture(make_bmp(3, 4, lambda x, y: (9, 9, 9))))

    def test_cut_short_file(self):
        self.assertFalse(check_picture(b'BM'))


if __name__ == '__main__':
    unittest.main()
