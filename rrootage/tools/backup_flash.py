#!/usr/bin/env python3
"""整片备份板上的 SPI Flash（W25Q64 8 MiB）到文件，作为"动 Flash 之前的退路"。

用法：
  python tools/backup_flash.py [输出文件] [--addr 0x0] [--len 0x800000]

注意：flash_tool 走 jtag_bridge，会先给 FPGA 灌 flash-loader —— 板上正在跑的
游戏会立刻停（重新烧回原镜像即可恢复）。备份文件是 Flash 的原始字节，
需要还原时用 board/flash_tool.py write <addr> <file> 分段写回。
"""
import argparse
import hashlib
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BOARD = os.path.join(ROOT, 'board')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out', nargs='?', default=os.path.join(ROOT, 'tmp', 'flash_full.bin'))
    ap.add_argument('--addr', default='0x0')
    ap.add_argument('--len', default='0x800000')
    a = ap.parse_args()

    import os.path as _p
    a.out = _p.abspath(a.out)   # flash_tool 以 board/ 为工作目录，必须给绝对路径
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    n = int(a.len, 0)
    print('备份 0x%X..0x%X (%d B) -> %s' % (int(a.addr, 0), int(a.addr, 0) + n, n, a.out))
    r = subprocess.run([sys.executable, 'flash_tool.py', 'read', a.addr, a.len, a.out],
                       cwd=BOARD)
    if r.returncode != 0 or not os.path.exists(a.out):
        raise SystemExit('!! 备份失败')
    d = open(a.out, 'rb').read()
    print('读回 %d B  sha256 %s' % (len(d), hashlib.sha256(d).hexdigest()))
    if len(d) != n:
        print('!! 注意：期望 %d B，实际 %d B' % (n, len(d)))


if __name__ == '__main__':
    main()
