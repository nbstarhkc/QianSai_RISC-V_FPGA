"""世界地图载荷写入 Flash 0x700000（wm4 整图分页）。

备份整段扇区 -> 写入 -> 独立读回比对 -> 恢复游戏 bit（JTAG Bridge 编程会重配 FPGA）。
存档区 0x7FE000..0x7FFFFF 不得覆盖；载荷超限直接拒绝。物理断电冷启动仍需现场验证。

用法（Efinity python，setup.bat 环境）：python stream/scripts/flash_world_map.py
"""
import argparse
import os
import re
import subprocess
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
MAP_BIN = ROOT / 'firmware' / 'kit' / 'world_map.bin'
MAP_ADDR = 0x700000
SAVE_ADDR = 0x7FE000


def decode_hex(path):
    out = bytearray()
    for line in Path(path).read_text().splitlines():
        line = line.strip()
        if line:
            out.append(int(line, 16))
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--jtag-clock', type=int, choices=(1000000, 3000000, 6000000),
                    default=6000000)
    args = ap.parse_args()
    ef = Path(os.environ['EFINITY_HOME'])
    bit = ROOT / 'outflow' / 'riscv_hdmi.bit'
    data = MAP_BIN.read_bytes()
    if MAP_ADDR + len(data) > SAVE_ADDR:
        raise SystemExit('world_map payload would touch the save sectors (0x7FE000)')
    logdir = ROOT / 'logs' / time.strftime('wmap_%Y%m%d_%H%M%S')
    logdir.mkdir(parents=True)
    payload_hex = logdir / 'world_map.hex'
    payload_hex.write_text(''.join(f'{b:02X}\n' for b in data))
    ef_python = ef / 'python311/bin/python.exe'
    guard = ROOT / 'scripts' / 'flash_programmer_guard.py'
    env = os.environ.copy()
    ef_str = str(ef).replace('\\', '/')
    env['PATH'] = f'{ef_str}/python311/bin;{ef_str}/bin;{ef_str}/pgm/bin;{ef_str}/debugger/bin;' + env.get('PATH', '')
    env['PYTHONHOME'] = f'{ef_str}/python311'
    env['PYTHONPATH'] = f'{ef_str}/debugger/bin;{ef_str}/pgm/bin'
    env['EFINITY_HOME'] = ef_str
    env['EFXPGM_HOME'] = f'{ef_str}/pgm'
    env['EFXDBG_HOME'] = f'{ef_str}/debugger'
    env['EFINITY_USER_DIR_INI'] = os.environ.get('LOCALAPPDATA', '').replace('\\', '/') + '/efinity/user_dir.ini'

    def run(params, name, required=None):
        launcher = [str(ef_python), str(guard), *map(str, params)]
        r = subprocess.run(launcher, cwd=ROOT, env=env, capture_output=True,
                           text=True, errors='replace', timeout=1800)
        text = r.stdout + r.stderr
        (logdir / name).write_text(text, encoding='utf-8')
        if required and required not in text:
            raise RuntimeError(name + ' failed (marker missing)')
        if r.returncode:
            raise RuntimeError(name + ' failed')
        return text

    targets = run(['--list_usb'], 'usb.log')
    urls = re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)', targets)
    if len(urls) != 1:
        raise RuntimeError('Expected one FT4232H JTAG interface')
    common = ['--url', urls[0], '--board_profile',
              'Generic Board Profile Using FT4232H',
              '--jtag_clock_freq', str(args.jtag_clock)]
    run([ef / 'pgm/fli/titanium/u10660A79.bit', '-m', 'jtag', *common], 'bridge.log')
    n = (len(data) + 0xffff) & ~0xffff
    try:
        run(['-m', 'jtag_bridge', '--jtag_bridge_mode', 'read', '--address',
             str(MAP_ADDR), '--num_bytes', str(n), '-o',
             logdir / 'world_map_before.hex', *common], 'backup.log')
        run([str(payload_hex), '-m', 'jtag_bridge', '--jtag_bridge_mode', 'all',
             '--verify_method', 'hostx1', '--address', str(MAP_ADDR), *common],
            'write.log', 'Flash verify successful')
        readback = logdir / 'world_map_readback.hex'
        run(['-m', 'jtag_bridge', '--jtag_bridge_mode', 'read', '--address',
             str(MAP_ADDR), '--num_bytes', str(len(data)), '-o', readback, *common],
            'read.log')
        if decode_hex(readback) != data:
            raise RuntimeError('world_map Flash readback mismatch')
        print('world_map: %d bytes stored at 0x%08x; readback identical.' % (
            len(data), MAP_ADDR), flush=True)
    finally:
        run([str(bit), '-m', 'jtag', *common], 'restore_fpga.log')
    print('game FPGA restored over JTAG. Logs:', logdir)


if __name__ == '__main__':
    main()
