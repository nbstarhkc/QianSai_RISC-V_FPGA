"""Programming failures must not be mistaken for successful Flash writes."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from flash_image import validate_programmer_result
from flash_programmer_guard import skip_unchanged_status


class FlashStatus:
    def __init__(self, status=0, status2=0, clear_wel=True):
        self.status, self.status2, self.clear_wel = status, status2, clear_wel
        self.disable_calls = 0

    def _read_status(self, sync): return self.status
    def _read_status2(self, sync): return self.status2
    def _disable_write(self, sync):
        self.disable_calls += 1
        if self.clear_wel: self.status &= ~2


class ProgrammerResults(unittest.TestCase):
    def test_unchanged_status_guard(self):
        flash = FlashStatus(status=2, status2=2)
        self.assertTrue(skip_unchanged_status(flash, 0))
        self.assertEqual((flash.status, flash.status2, flash.disable_calls), (0, 2, 1))

    def test_protection_changes_and_busy_are_not_skipped(self):
        for current, requested in [(4, 0), (0, 4), (1, 0)]:
            flash = FlashStatus(current)
            self.assertFalse(skip_unchanged_status(flash, requested))
            self.assertEqual(flash.disable_calls, 0)

    def test_uncleared_wel_is_an_error(self):
        with self.assertRaises(RuntimeError):
            skip_unchanged_status(FlashStatus(2, clear_wel=False), 0)

    def test_zero_exit_code_timeout_regression(self):
        with self.assertRaises(RuntimeError):
            validate_programmer_result(0, 'Unlock all sectors for write.\n'
                'Command timeout (1 cycles), aborting flash programming\n'
                'ERROR: problem occurred during jtag_bridge programming, aborting!')

    def test_write_needs_positive_confirmation(self):
        with self.assertRaises(RuntimeError):
            validate_programmer_result(0, 'Finished write in 25 seconds',
                                       'Flash verify successful')
        validate_programmer_result(0, 'Flash verify successful\nJTAG2SPI programming...done',
                                   'Flash verify successful')

    def test_error_overrides_success_marker(self):
        for code, message in [(1, 'Flash verify successful'),
                              (0, 'Flash verify successful\nERROR: restore failed')]:
            with self.subTest(code=code, message=message), self.assertRaises(RuntimeError):
                validate_programmer_result(code, message, 'Flash verify successful')


if __name__ == '__main__':
    unittest.main()
