"""Fast firmware loop: compile -> JTAG-load and verify DDR -> observe/grab a frame.

No FPGA synthesis or Flash write. Startup copies selected hot functions from DDR
to the 32 KiB OCR; ordinary code and assets stay in DDR. The application
takes about 5 s to compile and two minutes to download and fully read back.

Examples (after bin/setup.bat, with EFINITY_HOME set):
    python scripts/dev.py                 # build, load, watch UART 8 s
    python scripts/dev.py --observe 30    # watch longer (population ramps up)
    python scripts/dev.py --grab          # build, load, dump a frame to BMP
    python scripts/dev.py --no-build --grab   # just reload the current binary
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path

root = Path(__file__).resolve().parent.parent
efinity = os.environ.get('EFINITY_HOME')
toolchain = os.environ.get('EFINITY_RISCV_TOOLCHAIN')
if not efinity:
    raise SystemExit('EFINITY_HOME is not set')

ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument('--port', default='COM22')
ap.add_argument('--baud', type=int, default=230400)
ap.add_argument('--base', default='0x00800000')
ap.add_argument('--observe', type=float, default=8.0, help='seconds of UART to show')
ap.add_argument('--attach', action='store_true', help='observe/control the running application; do not build or reload')
ap.add_argument('--log', type=Path, help='retain UART in this file instead of overwriting logs/dev_uart.log')
ap.add_argument('--no-build', action='store_true', help='skip gcc, reload the existing .bin')
ap.add_argument('--grab', action='store_true', help='also request and save a frame')
ap.add_argument('--out', default=None, help='BMP path for --grab')
ap.add_argument('--run-seconds', type=float, default=0.0,
                help='let the board run this long BEFORE grabbing (population ramps up)')
ap.add_argument('--boot', action='store_true',
                help='capture the boot self-test output: hold the UART open across the '
                     'JTAG load, since boot prints before --observe can attach')
ap.add_argument('--send', default='', help='raw ASCII sent to the UART before observing '
                '(e.g. "C" bumps the burst cap: C->64, CC->128, CCC->256, CCCC->32)')
ap.add_argument('--send-at', type=float, default=0.0,
                help='seconds to wait after loading before --send (let the run settle)')
ap.add_argument('--keys', default='',
                help='timed key schedule during --observe: "sec:chars,sec:chars" '
                     '(e.g. "40:C,70:C,100:C" cycles the burst cap live)')
args = ap.parse_args()

image = root / 'firmware' / 'build' / 'blit.bin'


def build():
    from build_firmware import build as build_images
    t0=time.time()
    size=build_images()
    print('compiled in %.1fs (%d bytes)' % (time.time()-t0,size))


def load():
    from jtag_reload import load_ddr
    load_ddr(image, int(args.base,0), root/'logs/dev_load.log')


def quiesce_before_reload(port):
    """Drain a running game before JTAG halt, using the capture handshake."""
    port.reset_input_buffer()
    port.write(b'*\0%')
    text = ''
    deadline = time.monotonic() + 3.0
    while time.monotonic() < deadline:
        text += port.read(8192).decode('ascii', errors='replace')
        if 'GC hold' in text:
            (root/'logs/dev_reload_hold.log').write_text(text, encoding='utf-8')
            print('Game rendering drained before JTAG reload.', flush=True)
            return
    (root/'logs/dev_reload_hold.log').write_text(text, encoding='utf-8')
    if 'GC hub' in text or 'GC play' in text or 'RR frame=' in text:
        raise RuntimeError('Running game did not acknowledge GC hold; refusing an active-frame JTAG halt')
    # A fresh FPGA may be in its bootloader, or running a legacy Flash image
    # without this command. load_ddr still checks/drains the engine over JTAG.
    print('No game-center hold response; using boot/legacy JTAG drain.', flush=True)


def read_frame(port, deadline):
    """Collect FRM2 bands until a full frame arrives, then write a BMP."""
    import serial
    s = serial.Serial(port, args.baud, timeout=0.2)
    s.write(b'p')
    buf = bytearray()
    bands, hdr = {}, None
    diagnostics = bytearray()
    t0 = time.time()
    while time.time() - t0 < deadline:
        d = s.read(8192)
        if d:
            buf += d
        while True:
            i = buf.find(b'FRM2')
            if i < 0 or len(buf) < i + 12:
                break
            diagnostics += buf[:i]
            del buf[:i]
            if len(buf) < 12:
                break
            w = struct.unpack('<H', bytes(buf[4:6]))[0]
            h = struct.unpack('<H', bytes(buf[6:8]))[0]
            band, nbands = buf[8], buf[9]
            band_h = struct.unpack('<H', bytes(buf[10:12]))[0]
            need = 12 + w * band_h + 8 + 2
            if len(buf) < need:
                break
            body = bytes(buf[12:12 + w * band_h])
            want = int(bytes(buf[12 + w * band_h:12 + w * band_h + 8]), 16)
            del buf[:need]
            if sum(body) == want:
                bands[band] = body
                hdr = (w, h, nbands)
            else:
                print('  band %d checksum bad' % band)
        if hdr and len(bands) == hdr[2]:
            w, h, n = hdr
            full = b''.join(bands[k] for k in range(n))
            if len(full) != w * h:
                print('  bad frame size: header %dx%d, bands %s, total %d' %
                      (w, h, [(k, len(bands[k])) for k in range(n)], len(full)))
                bands = {}
                hdr = None
                continue
            out = Path(args.out) if args.out else (root / 'logs' / 'frames' / 'dev.bmp')
            out.parent.mkdir(parents=True, exist_ok=True)
            _bmp(out, w, h, full)
            diag=diagnostics.decode('ascii',errors='replace')
            out.with_suffix('.audit.log').write_text(diag,encoding='utf-8')
            match=re.search(r'AUDIT total=([0-9a-f]{8})',diag)
            hubaudit=re.search(r'HUBAUDIT total=([0-9a-f]{8})',diag)
            if hubaudit: print('hub reference audit mismatches:',int(hubaudit.group(1),16))
            if match: print('pixel audit mismatches:',int(match.group(1),16))
            s.close()
            # A frame dump without an audit is still a usable capture (the ported
            # games stream bands without the Kit's software reference); an audit
            # that exists and reports mismatches is a real failure.
            bad = int(match.group(1),16) if match else 0
            bad += int(hubaudit.group(1),16) if hubaudit else 0
            if bad:
                raise RuntimeError('Frame pixel audit failed; capture and audit log retained: '+str(out))
            return out, w, h
    s.close()
    print('no complete frame in %.0fs (%d/%s bands)' % (deadline, len(bands), hdr[2] if hdr else '?'))
    return None, 0, 0


def _bmp(path, w, h, rgb332):
    rs = (w * 3 + 3) // 4 * 4
    rows = bytearray()
    for y in range(h - 1, -1, -1):
        row = bytearray()
        base = y * w
        for x in range(w):
            v = rgb332[base + x]
            # Bytes are written in BMP order (B,G,R): hw.c packs R[7:5]:G[7:5]:B[7:6],
            # so the low two bits of v belong to blue, which is the first byte here.
            row += bytes(((v & 3) * 255 // 3, ((v >> 2) & 7) * 255 // 7, ((v >> 5) & 7) * 255 // 7))
        row += b'\x00' * (rs - len(row))
        rows += row
    bmp = bytearray()
    bmp += struct.pack('<2sIHHI', b'BM', 14 + 40 + len(rows), 0, 0, 14 + 40)
    bmp += struct.pack('<IiiHHIIiiII', 40, w, h, 1, 24, 0, len(rows), 2835, 2835, 0, 0)
    bmp += rows
    Path(path).write_bytes(bmp)


t_all = time.time()
if not args.no_build and not args.attach:
    build()

if args.boot and not args.attach:
    # Boot prints its self-tests within a second of the reset, so the port has to be
    # open BEFORE the load; attaching afterwards always misses them.
    import serial
    _s = serial.Serial(args.port, args.baud, timeout=0.2)
    quiesce_before_reload(_s)
    load()
    t0 = time.time()
    buf = b''
    while time.time() - t0 < 3.0:
        d = _s.read(4096)
        if d:
            buf += d
    _s.close()
    txt = buf.decode('ascii', errors='replace')
    (root / 'logs' / 'dev_boot.log').write_text(txt, encoding='utf-8')
    print('--- boot output ---')
    print(txt.strip())
    print('--- end boot ---')
    if args.observe <= 0:
        print('total %.1fs' % (time.time() - t_all))
        raise SystemExit(0)
elif not args.attach:
    import serial
    with serial.Serial(args.port, args.baud, timeout=0.2) as reload_port:
        quiesce_before_reload(reload_port)
    load()

# Let the board run (population ramps up) before looking at it.
if args.run_seconds > 0:
    time.sleep(args.run_seconds)

if args.observe > 0:
    import serial
    s = serial.Serial(args.port, args.baud, timeout=0.2)
    if args.send:
        if args.send_at > 0:
            time.sleep(args.send_at)
        for ch in args.send:
            s.write(ch.encode())
            time.sleep(0.15)          # one key per UI frame; the board is at ~60 Hz
        print('sent %r' % args.send)
    sched = []
    for item in args.keys.split(','):
        item = item.strip().strip('\'"')
        if not item:
            continue
        at, _, chars = item.partition(':')
        sched.append((float(at), chars.strip().strip('\'"')))
    sched.sort()
    t0 = time.time()
    buf = b''
    si = 0
    while time.time() - t0 < args.observe:
        el = time.time() - t0
        while si < len(sched) and el >= sched[si][0]:
            for ch in sched[si][1]:
                s.write(ch.encode())
                time.sleep(0.15)
            print('  t=%.0fs sent %r' % (el, sched[si][1]))
            si += 1
        d = s.read(4096)
        if d:
            buf += d
    s.close()
    txt = buf.decode('ascii', errors='replace')
    log_path = args.log if args.log else root / 'logs' / 'dev_uart.log'
    log_path.parent.mkdir(parents=True, exist_ok=True)
    log_path.write_text(txt, encoding='utf-8')
    fps = [int(v, 16) for v in re.findall(r'HW fps=([0-9a-f]{8})', txt)]
    uf = [int(v, 16) for v in re.findall(r'underflow=([0-9a-f]{8})', txt)]
    ax = [int(v, 16) for v in re.findall(r'axi_errors=([0-9a-f]{8})', txt)]
    al = [int(v, 16) for v in re.findall(r'alive=([0-9a-f]{8})', txt)]
    en = [int(v, 16) for v in re.findall(r'enemies=([0-9a-f]{8})', txt)]
    ld = [int(v, 16) for v in re.findall(r'load=([0-9a-f]{8})', txt)]
    if fps:
        b = sum(1 for f in fps if f < 55)
        print('fps %s  (%d/%d below 55)' % (fps, b, len(fps)))
    if uf: print('underflow max %d' % max(uf))
    if ax: print('axi_errors max %d' % max(ax))
    dr = [int(x, 16) for x in re.findall(r' fdrop=([0-9a-f]{8})', txt)]
    if dr: print('dropped frames: max %d per 60-frame phase, total %d' % (max(dr), sum(dr)))
    sd = [int(x, 16) for x in re.findall(r' sc_delta=([0-9a-f]{8})', txt)]
    if sd:
        print('scanout vsyncs per phase: min %d max %d -> true fps %.2f..%.2f'
              % (min(sd), max(sd), 3600.0 / max(sd), 3600.0 / max(1, min(sd))))
    if al: print('alive max %d  enemies max %d' % (max(al), max(en) if en else 0))
    if ld: print('load max %d = %.0f%% of frame' % (max(ld), max(ld) / 1666667.0 * 100))
    pk = [int(x, 16) for x in re.findall(r' peak=([0-9a-f]{8})', txt)]
    if pk: print('work peak max %d = %.0f%% of frame' % (max(pk), max(pk) / 1666667.0 * 100))
    for tag,pat in (('bg',' bg=([0-9a-f]{8})'),('enemy',' enemy=([0-9a-f]{8})'),('copy',' copy=([0-9a-f]{8})')):
        v=[int(x,16) for x in re.findall(pat,txt)]
        if v: print('  %-6s cycles/frame %d' % (tag, max(v)))
    for tag,pat in (('nbg',' nbg=([0-9a-f]{8})'),('nen',' nen=([0-9a-f]{8})'),('ncp',' ncp=([0-9a-f]{8})')):
        v=[int(x,16) for x in re.findall(pat,txt)]
        if v: print('  %-6s calls/frame  %d' % (tag, max(v)))
    for tag,pat in (('cap',' cap=([0-9a-f]{8})'),('cpu',' cpu=([0-9a-f]{8})')):
        v=[int(x,16) for x in re.findall(pat,txt)]
        if v: print('  %-6s max %d' % (tag, max(v)))
    # Per-phase table: only useful when several settings are exercised in one run
    # (--keys), because it lets each setting be read off against its own load.
    if args.keys:
        recs = re.findall(r'HW fps=([0-9a-f]{8})(.*?)(?=HW fps=|$)', txt, re.S)
        print('  --- per phase (cap, fps, nen, bg, enemy, peak, uf) ---')
        rows = []
        for fps, body in recs:
            g = lambda p, d=0: (lambda m: int(m.group(1), 16) if m else d)(re.search(p, body))
            rows.append((g(r'cap=([0-9a-f]{8})'), int(fps, 16),
                         g(r'nen=([0-9a-f]{8})'), g(r'bg=([0-9a-f]{8})'),
                         g(r'enemy=([0-9a-f]{8})'), g(r' peak=([0-9a-f]{8})'),
                         g(r'underflow=([0-9a-f]{8})')))
        for cap in sorted(set(r[0] for r in rows)):
            sel = [r for r in rows if r[0] == cap]
            def avg(i): return sum(r[i] for r in sel) // len(sel)
            print('    cap=%-4d n=%2d fps=%3d nen=%3d bg=%7d enemy=%7d peak=%7d uf=%d'
                  % (cap, len(sel), avg(1), avg(2), avg(3), avg(4), avg(5), avg(6)))
    if not fps:
        print('no report; tail:'); print(txt[-300:])

if args.grab:
    p, w, h = read_frame(args.port, 25)
    if not p:
        raise RuntimeError('No complete diagnostic frame received')
    print('frame %dx%d -> %s' % (w, h, p))


print('total %.1fs' % (time.time() - t_all))
