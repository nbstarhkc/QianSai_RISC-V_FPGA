"""Capture one real gameplay frame per game for the launcher preview panel.

Drives the board over UART (launch from the hub, walk each game's menus, play
for a while) and grabs the presented framebuffer over JTAG, so the preview
keeps the real ARGB8888 colours instead of the lossy RGB332 UART dump.

Usage (game center or any game already running on the board):
    python game_center/scripts/capture_previews.py            # all five
    python game_center/scripts/capture_previews.py kit ecs    # only these

Output: game_center/assets/previews/{kit,shmup,qb,ecs,rrootage}.bmp (640x360 RGB).
Then run `python game_center/scripts/make_previews.py` to rebuild the tables.
"""
import argparse
import re
import subprocess
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent.parent
OUT = ROOT / 'game_center' / 'assets' / 'previews'
PORT = 'COM22'
BAUD = 230400

# Order matches the five GC_* game ids in gc_common.h.
ORDER = ['kit', 'shmup', 'qb', 'ecs', 'rrootage']
LAUNCH_KEY = {'kit': '1', 'shmup': '2', 'qb': '3', 'ecs': '4', 'rrootage': '5'}

# How to leave each running game and land back on the hub.
BACK_KEYS = {
    # Kit: Q opens the pause menu (RESUME selected) -> S picks "return to main
    # menu" -> F opens the end-run confirm -> S picks "confirm" -> F lands on the
    # Kit main menu -> Q hands the display back to the hub.
    'kit': 'qsfsfq',
    'shmup': 'q',
    'qb': 'q',
    'ecs': 'q',
    'rrootage': 'q',
}

# Menu walk after the launch key, one key per UI frame.
START_KEYS = {
    'kit': 'fff',          # main menu -> character -> stage -> run
    'shmup': '',
    'qb': '',
    'ecs': '',
    'rrootage': 'f',
}

# Keys sent while playing so the capture shows motion, fire and enemies rather
# than a still frame. Each entry is (seconds after the game starts, keys).
PLAY = {
    'rrootage': [(0.5, '*\x10')],
    # The Kit autopilot dodges and attacks by itself; F only clears the upgrade
    # draft that opens on every level-up.
    'kit': [(3.0, 'f'), (6.0, 'f'), (9.0, 'f'), (12.0, 'f'), (15.0, 'f'),
            (18.0, 'f'), (21.0, 'f'), (24.0, 'f'), (27.0, 'f'), (30.0, 'f'),
            (33.0, 'f'), (36.0, 'f'), (39.0, 'f'), (42.0, 'f'), (45.0, 'f')],
    # The shot is taken early: the branch game only gives the ship three lives
    # and an unattended one runs out in a few seconds, which would capture the
    # GAME OVER card instead of gameplay.
    'shmup': [(0.6, 'f'), (1.6, 'a'), (2.4, 'f'), (3.2, 'd'), (3.9, 'f')],
    # quantum-burst is the branch's own game, so it keeps its LOGO -> MENU ->
    # PLAY flow: the first F (A button) starts play from the title screen, then
    # the ship is flown so the shot catches the nebula mid-stage instead of the
    # empty end of the 1664 px map.
    'qb': [(5.0, 'f'), (6.5, 'f'), (8.0, 'w'), (9.5, 'f'), (11.0, 'd'),
           (12.0, 'f')],
    'ecs': [(2.0, 'd'), (4.0, 's'), (6.0, 'a'), (8.0, 'w'), (10.0, 'd'),
            (12.0, 's'), (14.0, 'a'), (16.0, 'w'), (18.0, 'd'), (20.0, 'a'),
            (23.0, 's'), (26.0, 'd'), (30.0, 'a'), (34.0, 'd'), (38.0, 'w'),
            # F only ever dismisses the level-up card; spamming it right before
            # the grab is what keeps the shot from landing on that card.
            (41.0, 'f'), (42.6, 'f'), (43.8, 'f'), (44.4, 'f')],
}

# When to grab, i.e. how long the population is given to build up. The Kit is
# given longer so the horde and the level-up drafts are past their first wave.
SHOT_AT = {'kit': 45.0, 'shmup': 4.6, 'qb': 13.0, 'ecs': 44.7, 'rrootage': 7.0}

GAP = 0.45           # one key per rendered frame, plus margin


class Board:
    """One open UART for the whole run: the board prints its launch banner a
    few hundred milliseconds after the key, and a closed port loses it."""

    def __init__(self, port=PORT):
        self.ser = serial.Serial(port, BAUD, timeout=0.2)
        self._pending = ''

    def close(self):
        self.ser.close()

    def send(self, keys, gap=GAP):
        for k in keys:
            self.ser.write(k.encode())
            time.sleep(gap)

    def read(self, seconds):
        buf = self._pending
        self._pending = ''
        t0 = time.time()
        while time.time() - t0 < seconds:
            d = self.ser.read(8192)
            if d:
                buf += d.decode('ascii', errors='replace')
        return buf

    def wait_for(self, marker, timeout=15.0):
        """Drain UART until `marker` shows up; keep the tail for the next call."""
        buf = self._pending
        self._pending = ''
        t0 = time.time()
        while time.time() - t0 < timeout:
            d = self.ser.read(8192)
            if d:
                buf += d.decode('ascii', errors='replace')
                if marker in buf:
                    return True
        self._pending = buf[-400:]
        print('  warning: no %r within %.0fs (tail %r)' % (marker, timeout, buf[-120:]))
        return False


# Pixels that are only painted by a modal card (upgrade draft / level-up), used
# to reject a capture that landed on one instead of on gameplay.
CARD_PROBE = {'kit': (30, 95), 'ecs': (150, 120)}
CARD_COLOUR = {'kit': (21, 27, 38), 'ecs': (11, 18, 32)}


def shot_ok(name, path):
    probe = CARD_PROBE.get(name)
    if not probe:
        return True
    from PIL import Image
    return Image.open(path).convert('RGB').getpixel(probe) != CARD_COLOUR[name]


def capture(board, name, out_dir=OUT):
    """Grab the presented frame over JTAG while the board holds still.

    Halting the CPU mid-frame is what used to wedge the blit engine: its AXI
    traffic and the debug dump contend for DDR and a lost response leaves the
    ring slot wait timing out (FAIL=8). '%' makes the firmware drain the engine,
    print GC hold and idle, so the dump is safe; any key releases it.
    """
    out = out_dir / (name + '.bmp')
    out.parent.mkdir(parents=True, exist_ok=True)
    board.read(0.2)
    board.send('%')
    if not board.wait_for('GC hold', timeout=6.0):
        raise SystemExit('board did not enter the capture hold')
    subprocess.run([sys.executable, str(ROOT / 'scripts' / 'capture_frame_jtag.py'),
                    '--out', str(out)], check=True)
    board.send(' ', gap=0.1)
    board.read(0.3)
    print('  captured', out)
    return out


def detect_state(board, timeout=4.0):
    """Which screen is the board on? Games print on entry, the hub every 2 s."""
    tail = board.read(timeout)
    if 'GC hub' in tail:
        return 'hub'
    for name in ORDER:
        if 'GC play ' + name in tail or ('GC kit' in tail and name == 'kit'):
            return name
    if 'HW fps=' in tail:
        return 'kit'
    return 'unknown'


# Kit scene ids (firmware/kit/runtime.h) and the key that advances each one
# towards the hub. The Kit reports `scene=` in its one-second telemetry, so the
# walk is driven by what the board says instead of a blind key sequence.
K_MAIN, K_CHARACTER, K_STAGE, K_POWER = 0, 1, 2, 3
K_RUN, K_DRAFT, K_CHEST, K_PAUSE = 4, 5, 6, 7
K_DEAD, K_WIN, K_QUIT = 8, 9, 10
KIT_BACK = {
    K_RUN: 'q',          # pause menu, RESUME selected
    K_PAUSE: 'sf',       # select "return to main menu", confirm
    K_QUIT: 'sf',        # select "confirm end run", confirm
    K_MAIN: 'q',         # hand the display back to the hub
    K_CHARACTER: 'q', K_STAGE: 'q', K_POWER: 'q',
    K_DRAFT: 'f', K_CHEST: 'f', K_DEAD: 'f', K_WIN: 'f',
}


def kit_field(board, field, seconds=2.2):
    """Latest value of one Kit telemetry field, or None if it never came."""
    tail = board.read(seconds)
    hits = re.findall(field + r'=([0-9a-fA-F]{8})', tail)
    return int(hits[-1], 16) if hits else None


def kit_scene(board):
    """Latest Kit scene id (firmware/kit/runtime.h), or None if it never came."""
    return kit_field(board, 'scene')


def kit_ensure(board, key, field, tries=3):
    """Turn a Kit playback switch on. The two switches are toggles and survive
    across launches, so the telemetry decides instead of a blind key press."""
    for _ in range(tries):
        if kit_field(board, field) == 1:
            return True
        board.send(key)
    return kit_field(board, field) == 1


def kit_to_hub(board):
    scene, step = None, 0
    for _ in range(40):
        now = kit_scene(board)
        if now is None:
            return False
        if now != scene:
            scene, step = now, 0
        keys = KIT_BACK[scene]
        board.send(keys[min(step, len(keys) - 1)])
        step += 1
        if scene == K_MAIN and board.wait_for('GC hub', timeout=4.0):
            return True
    return False


def to_hub(board, state):
    """Walk back to the hub. The ported games leave on a single Q; the Kit needs
    a scene-driven walk, because a fixed key sequence gets swallowed by whatever
    screen (draft, pause, end-run confirm) the capture happened to stop on."""
    if state == 'hub':
        return
    print('  leaving %s' % state)
    if state in ('kit', 'unknown'):
        if kit_to_hub(board):
            return
    elif state in BACK_KEYS:
        for _ in range(3):
            board.send(BACK_KEYS[state])
            if board.wait_for('GC hub', timeout=6.0):
                return
    raise SystemExit('could not return to the hub (board state unknown)')


def shoot(board, name, out_dir=OUT):
    print('capturing %s' % name)
    # Flush whatever the current screen is still printing so the launch banner
    # of this game is unambiguous.
    board.read(0.3)
    board.send(LAUNCH_KEY[name])
    if not board.wait_for('GC play ' + name, timeout=12.0):
        raise SystemExit('launch of %s never reported' % name)
    t0 = time.time()
    if START_KEYS[name]:
        time.sleep(0.6)
        board.send(START_KEYS[name], gap=0.9)
    if name == 'kit':
        # Autopilot dodges and attacks on its own, god mode keeps the shot from
        # turning into a game-over card while the horde builds up.
        kit_ensure(board, 'o', 'autopilot')
        kit_ensure(board, 'g', 'god')
    for at, keys in PLAY[name]:
        dt = at - (time.time() - t0)
        if dt > 0:
            time.sleep(dt)
        board.send(keys)
    path = None
    for attempt in range(4):
        dt = SHOT_AT[name] + attempt * 0.8 - (time.time() - t0)
        if dt > 0:
            time.sleep(dt)
        if name in CARD_PROBE:
            board.send('f')          # dismiss whatever card is on screen
        path = capture(board, name, out_dir)
        if shot_ok(name, path):
            return path
        print('  %s landed on a menu card, retrying' % name)
    return path


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('games', nargs='*', default=None,
                    help='subset of %s (default: all)' % ' '.join(ORDER))
    ap.add_argument('--stay', action='store_true',
                    help='do not return to the hub after the last capture')
    ap.add_argument('--out-dir', type=Path, default=OUT,
                    help='where to write the captures (default: assets/previews)')
    args = ap.parse_args()
    wanted = [g for g in (args.games or ORDER) if g in ORDER]
    if not wanted:
        raise SystemExit('no known game selected')

    board = Board()
    try:
        state = detect_state(board)
        print('board state:', state)
        to_hub(board, state)

        for i, name in enumerate(wanted):
            shoot(board, name, args.out_dir)
            if args.stay and i == len(wanted) - 1:
                break
            to_hub(board, name)
    finally:
        board.close()
    print('done; run make_previews.py to rebuild the preview tables')


if __name__ == '__main__':
    main()
