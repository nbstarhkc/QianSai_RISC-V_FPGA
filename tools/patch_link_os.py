# -*- coding: utf-8 -*-
"""链接区扩 16 KB + 构建默认 -Os（代码更小、I-cache 更友好、且能装下）。"""
import io

CRL = chr(13) + chr(10)
BS = chr(92)

p = 'firmware/link_app.ld'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'
old = "MEMORY { ddr (rwx) : ORIGIN = 0x00001000, LENGTH = 0x000A0000 }"
new = ("/* 0xA1000..0xB0000 之间原本空着 61 KB（栈从 0xB0000 向下长），\n"
       "   应用涨到约 660 KB 后 0xA0000 装不下 —— 扩 16 KB，仍给栈留 44 KB。 */\n"
       "MEMORY { ddr (rwx) : ORIGIN = 0x00001000, LENGTH = 0x000A4000 }")
assert old in s, 'ld'
s = s.replace(old, new.replace('\n', CR), 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok link_app.ld -> 0xA4000')

p = 'firmware/build_game.sh'
s = io.open(p, encoding='utf-8', newline='').read()
old2 = 'exec python "$ROOT/tools/build_game.py" --bake ' + BS
new2 = 'exec python "$ROOT/tools/build_game.py" --opt Os --bake ' + BS
assert old2 in s, 'sh'
s = s.replace(old2, new2, 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok build_game.sh -> --opt Os')
