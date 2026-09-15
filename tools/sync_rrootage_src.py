#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 rRootage 引擎（rrootage_engine）的源码镜像进本仓库（board/rrootage/）。

为什么需要它：`rrootage_engine/` 不是 git 仓库，只有 `board/` 是；C/Python 源码
（sim/ firmware/ tools/ docs/ README）本来在仓库外，不入库就会丢。
这个脚本把**源码**同步成仓库内的镜像，让整份工作都在同一个分支里。

只同步源码，不含构建产物/二进制/第三方参考实现。文件清单由 INCLUDE 规则决定；
`board/rrootage/MIRROR_README.md` 不会被覆盖。

用法：
    python board/tools/sync_rrootage_src.py           # 同步（复制/更新）
    python board/tools/sync_rrootage_src.py --check    # 只报告差异，不写盘
退出码：--check 模式下有差异返回 1，否则 0。
"""
import argparse
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))          # board/tools
BOARD = os.path.dirname(HERE)                              # board   （仓库根）
ENGINE = os.path.dirname(BOARD)                            # rrootage_engine
MIRROR = os.path.join(BOARD, 'rrootage')

# (源目录相对 ENGINE, 允许的扩展名)
RULES = [
    ('sim', ('.c', '.h', '.md')),
    ('firmware', ('.c', '.h', '.S', '.ld', '.sh', '.ps1')),
    ('tools', ('.py', '.c', '.h', '.md', '.txt', '.bat')),   # .bat = 键盘控制启动器
    ('docs', ('.md',)),
]
# 顶层单文件
TOP_FILES = ('README.md',)
TOP_GLOBS = ('工作交接_',)
# 永不镜像
SKIP_NAMES = {'MIRROR_README.md'}
SKIP_DIRS = {'ref', '__pycache__', 'barrage', 'assets', 'build', 'tmp', 'art', 'art2'}


def same_file(a, b):
    """比较内容；忽略换行差异（仓库开了 core.autocrlf，checkout 后是 CRLF，
    而源在磁盘上是 LF —— 只差换行不该算“有差异”）。"""
    da = open(a, 'rb').read()
    db = open(b, 'rb').read()
    if da == db:
        return True
    return (da.replace(bytes([13, 10]), bytes([10]))
            == db.replace(bytes([13, 10]), bytes([10])))


def collect():
    """返回 {相对镜像路径: 绝对源路径}"""
    out = {}
    for sub, exts in RULES:
        d = os.path.join(ENGINE, sub)
        if not os.path.isdir(d):
            continue
        for root, dirs, files in os.walk(d):
            dirs[:] = [x for x in dirs if x not in SKIP_DIRS]
            for f in files:
                if not f.lower().endswith(exts) or f in SKIP_NAMES:
                    continue
                src = os.path.join(root, f)
                rel = os.path.relpath(src, ENGINE).replace('\\', '/')
                out[rel] = src
    for f in sorted(os.listdir(ENGINE)):
        p = os.path.join(ENGINE, f)
        if not os.path.isfile(p):
            continue
        if f in TOP_FILES or any(f.startswith(g) for g in TOP_GLOBS):
            if f.lower().endswith(('.md', '.txt')) and f not in SKIP_NAMES:
                out[f] = p
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true', help='只报告差异，不写盘')
    a = ap.parse_args()
    files = collect()
    new = changed = same = 0
    for rel, src in sorted(files.items()):
        dst = os.path.join(MIRROR, rel.replace('/', os.sep))
        if not os.path.exists(dst):
            new += 1
            print('新增  %s' % rel)
        elif not same_file(src, dst):
            changed += 1
            print('更新  %s' % rel)
        else:
            same += 1
            continue
        if not a.check:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.copyfile(src, dst)
    # 镜像里有、源里没有的（源码被删/改名）→ 报告，不自动删
    extra = []
    for root, _dirs, fs in os.walk(MIRROR):
        for f in fs:
            if f in SKIP_NAMES:
                continue
            full = os.path.join(root, f)
            rel = os.path.relpath(full, MIRROR).replace(os.sep, '/')
            if rel not in files:
                extra.append(rel)
    if extra:
        print('\n镜像里多出来（源里已删/改名，需人工确认）：')
        for e in sorted(extra):
            print('  %s' % e)
    print('\n%d 个源文件：新增 %d，更新 %d，未变 %d，多余 %d'
          % (len(files), new, changed, same, len(extra)))
    if a.check and (new or changed):
        print('（--check：有差异，未写盘）')
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
