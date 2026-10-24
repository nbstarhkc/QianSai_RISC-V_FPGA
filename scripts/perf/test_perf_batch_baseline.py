"""Small fail-closed checks for the baseline comparator; no simulator required."""
import tempfile
from pathlib import Path
import unittest

from perf_batch_probe import (BACKGROUND, FRAME_WORDS, GUARD_WORDS,
                              check_pixels, read_pixels)


class BaselineComparisonTests(unittest.TestCase):
    def setUp(self):
        self.frame = [BACKGROUND] * (FRAME_WORDS + 2 * GUARD_WORDS)
        # Deliberately cover y=200, outside the old abbreviated hash region.
        self.offset = GUARD_WORDS + 200 * 640 + 100

    def valid(self):
        normal = self.frame.copy()
        normal[self.offset] = 0xff805030
        swapped = self.frame.copy()
        swapped[self.offset] = 0xff308050
        return normal, swapped

    def test_full_frame_and_order_sensitive_negative(self):
        normal, swapped = self.valid()
        result = check_pixels(normal.copy(), normal, swapped)
        self.assertEqual(result['changed_pixels'], 1)
        self.assertEqual(result['swapped_layer_mismatches'], 1)

    def test_empty_background_fails(self):
        with self.assertRaisesRegex(AssertionError, 'empty rendering'):
            check_pixels(self.frame, self.frame, self.frame)

    def test_missing_negative_control_fails(self):
        normal, _ = self.valid()
        with self.assertRaisesRegex(AssertionError, 'swapped'):
            check_pixels(normal, normal, normal)

    def test_real_y_mismatch_fails(self):
        normal, swapped = self.valid()
        with self.assertRaisesRegex(AssertionError, 'pixel mismatch'):
            check_pixels(self.frame, normal, swapped)

    def test_either_guard_fails(self):
        normal, swapped = self.valid()
        for index in (0, len(normal) - 1):
            damaged = normal.copy()
            damaged[index] = 0
            with self.assertRaisesRegex(AssertionError, 'guard changed'):
                check_pixels(damaged, normal, swapped)

    def test_truncated_or_unknown_export_fails(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'pixels.hex'
            for text in ('ff102030\n', 'xxxxxxxx\n', '@00001000\n'):
                path.write_text(text)
                with self.assertRaises(AssertionError):
                    read_pixels(path)


if __name__ == '__main__':
    unittest.main()
