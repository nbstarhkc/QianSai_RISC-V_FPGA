"""Host coverage for the multiline firmware timing protocol."""
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from measure_simple_barrage import records


class TimingProtocol(unittest.TestCase):
    def test_multiline_scan_and_partial_tail(self):
        text = ('boot\r\nSTORMS n=00000144\r\n work=00190000\r\n miss=00000000\r\n'
                ' ok=00000001\r\n max=00000144\r\n fail=00000000\r\n step=00000004\r\n'
                'STORMS n=00000148\r\n work=001a0000\r\n miss=0000003c\r\n'
                ' ok=00000000\r\n max=00000144\r\n fail=00000148\r\n step=0000')
        rows = records(text, 'STORMS n=', ' step=')
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]['n'], 324)
        rows = records(text + '0004\r\n', 'STORMS n=', ' step=')
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[-1]['fail'], 328)
        self.assertEqual(rows[-1]['miss'], 60)

    def test_cpu_64bit_elapsed_and_scene_hash(self):
        text = ('ACCEPT n=00000144\r\n sw=00000001\r\n frames=0000003c\r\n'
                ' elapsed_hi=00000001\r\n elapsed_lo=ffffffff\r\n'
                ' scene_begin=a1234567\r\n scene_end=a1234567\r\n visible=00000145\r\n')
        row, = records(text, 'ACCEPT n=', ' visible=')
        self.assertEqual(row['frames'], 60)
        self.assertEqual((row['elapsed_hi'] << 32) + row['elapsed_lo'], 8589934591)
        self.assertEqual(row['scene_begin'], row['scene_end'])


if __name__ == '__main__':
    unittest.main()
