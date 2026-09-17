#!/usr/bin/env python3
"""应用中心（GAME CENTER）：组织 Flash 上的"合并镜像 + 各应用槽"，并给出烧写命令。

布局（板上 W25Q64 8 MiB）：

  偏移        内容
  0x000000    合并镜像（Efinix 官方 selectable_flash_image / internal 模式）
                image0 (CBSEL=0) = golden：应用中心菜单所在位流
                image1 (CBSEL=1) = 第二个镜像（验证 CBSEL/CONFIG 切换用）
  0x380000    菜单 app      （QBAP 头，word[2]=0xC0000 → 装到 DDR 0xC0000）
  0x390000    游戏 app      （QBAP 头，word[2]=0     → 装到 DDR 0x1000）

用法：
  python tools/make_bootcenter.py --image-a tmp/bootcenter/imageA.hex \\
                                 --image-b tmp/bootcenter/imageB.hex
  加 --flash 直接按顺序烧进 Flash（会先给 FPGA 灌 flash-loader，游戏会停）

注意：官方合并工具 multi_image_merger.py 必须用 Efinity 自带的 python311 跑
（脚本用了 match 语法，系统 python 3.8 会语法错误）。
"""
import argparse
import os
import struct
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EFINITY = r'D:\Efinity\2026.1'
MERGER = os.path.join(EFINITY, 'pgm', 'bin', 'multi_image_merger.py')
PY311 = os.path.join(EFINITY, 'python311', 'bin', 'python.exe')
SETUP = os.path.join(EFINITY, 'bin', 'setup.bat')

MENU_SLOT = 0x380000
GAME_SLOT = 0x390000
MENU_DEST = 0xC0000     # 菜单链接在应用区之上、帧缓冲之下
GAME_DEST = 0x1000      # 游戏 app 的经典入口

WORK = os.path.join(ROOT, 'tmp', 'bootcenter')


def qbap(src, dst, dest, tag):
    """QBAP | len | load-addr | 0 | image   （word[2]=0 表示经典的 0x1000）"""
    data = open(src, 'rb').read()
    blob = b'QBAP' + struct.pack('<III', len(data), dest, 0) + data
    open(dst, 'wb').write(blob)
    print('%-10s %s  (%d B = 16 头 + %d app, 载入 DDR 0x%X)'
          % (tag, os.path.relpath(dst, ROOT), len(blob), len(data), dest))
    return blob


def run_merger(images, out_hex):
    """官方多镜像合并：CBSEL[1:0] 按顺序对应 image0..3。

    工具会在自己的输出目录里跑，而且对绝对路径/引号组合很挑，所以先把输入
    拷进输出目录、只传文件名（实测这样最稳）。"""
    outdir = os.path.dirname(os.path.abspath(out_hex))
    os.makedirs(outdir, exist_ok=True)
    names = []
    for img in images:
        dst = os.path.join(outdir, os.path.basename(img))
        if os.path.abspath(img) != os.path.abspath(dst):
            shutil.copyfile(img, dst)
        names.append(os.path.basename(dst))
    cmd = ('call "%s" >nul 2>&1 && "%s" "%s" -m selectable_flash_image -t internal'
           % (SETUP, PY311, MERGER))
    for n in names:
        cmd += ' -ifile %s' % n
    cmd += ' -o %s' % os.path.basename(out_hex)
    # ！！合并工具在输出已存在时不会覆盖，会静默沿用上一次的旧文件 —— 必须先删。
    # 本轮踩过：重新合并"成功"了，但写进 Flash 0x0 的还是旧镜像（断电灰屏）。
    if os.path.exists(out_hex):
        os.remove(out_hex)
    # 直接 subprocess(['cmd','/c',长命令]) 会被 cmd 的引号规则吃掉，静默失败；
    # 写成一个临时 .cmd 再执行最稳（实测）。
    bat = os.path.join(outdir, '_merge_bootcenter.cmd')
    with open(bat, 'w', newline='\r\n') as f:
        f.write('@echo off\n' + cmd + '\n')
    r = subprocess.run(['cmd', '/d', '/c', bat], capture_output=True, text=True,
                       errors='replace', cwd=outdir, timeout=900)
    out = r.stdout + r.stderr
    print('\n'.join(l for l in out.splitlines() if l.strip()))
    if not os.path.exists(out_hex):
        raise SystemExit('!! 合并失败：没有产出 %s' % out_hex)
    data = open(out_hex, 'rb').read()
    n = data.count(b'\n')
    print('合并镜像 %s：%d 行（= 镜像区字节数 0x%X）' % (os.path.basename(out_hex), n, n))
    try:   # 打印镜像0 头部的 "Generated:" 时间戳，确认合进去的是刚编的那一份
        first = bytes(int(x, 16) for x in data.split(b'\n')[:120] if x)
        print('  镜像0 头: %s' % first[:62].decode('ascii', 'replace').replace('\n', ' | '))
    except Exception as e:
        print('  (头部解析跳过: %s)' % e)
    return n


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--image-a', default=os.path.join(WORK, 'imageA.hex'),
                    help='golden 镜像（CBSEL=0，应用中心菜单所在位流）')
    ap.add_argument('--image-b', default=os.path.join(WORK, 'imageB.hex'),
                    help='第二个镜像（CBSEL=1）')
    ap.add_argument('--menu', default=os.path.join(ROOT, 'firmware', 'build', 'menu.bin'))
    ap.add_argument('--game', default=os.path.join(ROOT, 'firmware', 'build', 'game.bin'))
    ap.add_argument('--flash', action='store_true', help='直接烧写（会打断板上的游戏）')
    a = ap.parse_args()

    # 官方合并工具会在输出目录里跑，所有路径都给绝对路径
    a.image_a, a.image_b = os.path.abspath(a.image_a), os.path.abspath(a.image_b)
    a.menu, a.game = os.path.abspath(a.menu), os.path.abspath(a.game)
    os.makedirs(WORK, exist_ok=True)
    if not os.path.exists(a.menu):
        raise SystemExit('!! 没有 %s，先跑 firmware/build_menu.sh' % a.menu)
    if not os.path.exists(a.game):
        raise SystemExit('!! 没有 %s，先跑 firmware/build_game.sh' % a.game)

    print('== 应用槽 ==')
    qbap(a.menu, os.path.join(WORK, 'menu_flash.bin'), MENU_DEST, 'menu')
    qbap(a.game, os.path.join(WORK, 'game_flash.bin'), GAME_DEST, 'game')

    print('\n== 合并镜像 ==')
    for p in (a.image_a, a.image_b):
        if not os.path.exists(p):
            raise SystemExit('!! 缺少镜像 %s' % p)
    n = run_merger([a.image_a, a.image_b], os.path.join(WORK, 'merged.hex'))

    cmds = [
        ('镜像区', 0x0, os.path.join(WORK, 'merged.hex'), str(n)),
        ('菜单 app', MENU_SLOT, os.path.join(WORK, 'menu_flash.bin'), None),
        ('游戏 app', GAME_SLOT, os.path.join(WORK, 'game_flash.bin'), None),
    ]
    print('\n== 烧写命令（在 board/ 目录执行）==')
    for name, addr, path, num in cmds:
        cmd = 'python flash_tool.py write 0x%X %s%s' % (
            addr, os.path.relpath(path, os.path.join(ROOT, 'board')).replace('\\', '/'),
            (' ' + num) if num else '')
        print('  # %s\n  %s' % (name, cmd))

    if a.flash:
        print('\n== 烧写 ==')
        for name, addr, path, num in cmds:
            args = [sys.executable, 'flash_tool.py', 'write', hex(addr), path]
            if num:
                args.append(num)
            print('--- %s ---' % name)
            r = subprocess.run(args, cwd=os.path.join(ROOT, 'board'))
            if r.returncode != 0:
                raise SystemExit('!! %s 烧写失败' % name)
        print('\n烧写完成：断电重上电（或按复位）后应从 0x0 的 golden 镜像启动应用中心。')


if __name__ == '__main__':
    main()
