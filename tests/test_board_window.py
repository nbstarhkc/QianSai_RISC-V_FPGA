"""Exercise the actual controller tick without a GUI, Win32, or serial port."""
import ast
from pathlib import Path
from types import SimpleNamespace
import unittest


class Widget:
    def config(self, **kwargs):
        pass

    def after(self, *args):
        pass

    def winfo_id(self):
        return 1


class ControllerTest(unittest.TestCase):
    def test_held_buttons_heartbeat_and_focus_release(self):
        source = Path(__file__).resolve().parents[1] / 'scripts/board_window.py'
        tree = ast.parse(source.read_text(encoding='utf-8'))
        window_class = next(n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == 'Window')
        current_time = [1.0]
        scope = {'Link': object, 'time': SimpleNamespace(monotonic=lambda: current_time[0])}
        exec(compile(ast.Module(body=[window_class], type_ignores=[]), str(source), 'exec'), scope)
        window = scope['Window'].__new__(scope['Window'])
        sent = []
        held = {0x44, 0x46}
        focused = [True]
        window.link = SimpleNamespace(send=sent.append, pop_line=lambda: '')
        window.u = SimpleNamespace(GetAsyncKeyState=lambda vk: 0x8000 if vk in held else 0)
        window._focused = lambda: focused[0]
        window._fg_pid = window._fg = window.root_hwnd = lambda: 1
        window.pid = 1
        window.foc = window.frame = window.dbg = window.dir = window.log = window.root = Widget()
        window.masks = [((0x44, 0x27), 2), ((0x46, 0x20, 0x4a), 16), ((0x4b, 0x58), 32)]
        window.mask_labels = ['right', 'fire', 'secondary']
        window.taps = [(0x51, b'q')]
        window.last_down = {}
        window.last_mask = -1
        window.last_state_send = 0
        window.sent = 0
        window.status = ''
        window._tick()
        self.assertEqual(sent, [b'*\x12'])
        current_time[0] += 0.016
        window._tick()
        self.assertEqual(len(sent), 1)
        current_time[0] += 0.1
        window._tick()
        self.assertEqual(sent[-1], b'*\x12')
        focused[0] = False
        window._tick()
        self.assertEqual(sent[-1], b'*\0')
        focused[0] = True
        held.clear()
        held.add(0x4b)
        window._tick()
        self.assertEqual(sent[-1], b'*\x20')


if __name__ == '__main__':
    unittest.main()
