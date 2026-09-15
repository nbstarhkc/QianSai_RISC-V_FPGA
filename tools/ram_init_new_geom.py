# -*- coding: utf-8 -*-
"""把 boot.bin（邻居的 UART bootloader，<=3KB）按**新 SoC 几何**写成 RAM 初始化文件。

背景：
  - `build_boot.ps1` 按旧几何写 4 lane x 1024 word（32 位数据宽度）。
  - 重新生成 SoC 后，RTL 变成 `reg [7:0] ram_symbol0..7 [0:511]`，
    即 8 lane x 512 字节（64 位数据宽度），用 $readmemb 读 8 个文件。
    生成器自己塞的是**默认 loader**，不是邻居的定制 loader（APP1/ASET/QBAP 协议）。
  - 所以内容用邻居的 loader，布局按新几何重排，写到三个可能被解析的目录。
"""
import os

BOARD = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NAME = 'EfxSapphireSoc.v_toplevel_system_ramA_logic_ram_symbol%d.bin'
DIRS = [BOARD, os.path.join(BOARD, 'ip', 'soc'),
        os.path.join(BOARD, 'ip', 'soc', 'source', 'hardware', 'netlist')]

img = bytearray(4096)
boot = open(os.path.join(BOARD, 'firmware', 'build', 'boot.bin'), 'rb').read()
assert len(boot) <= 3072, 'loader too big: %d' % len(boot)
img[0:len(boot)] = boot

for lane in range(8):
    lines = [format(img[w * 8 + lane], '08b') for w in range(512)]
    text = '\n'.join(lines) + '\n'
    for d in DIRS:
        if os.path.isdir(d):
            with open(os.path.join(d, NAME % lane), 'w', newline='\n') as f:
                f.write(text)

# 只写新几何（8 lane x 512）：RTL 是 `reg [7:0] ram_symbol0..7 [0:511]`，
# 每个文件 512 行。旧几何（4 lane x 1024）已不再被引用，不能混写同名文件。
print('RAM init written: 8 lanes x 512 (new geometry), %d loader bytes' % len(boot))
