# -*- coding: utf-8 -*-
"""修键盘脚本的真 bug：WASD 永远没反应（方向键却好使）。

原因：VK 映射表里方向键和字母键指向同一个字符（'a' 有 0x25 和 0x41 两个 VK），
而 held[] 是按**字符**记的；循环按字典序先处理 0x25：
  按下字母 A 时 → 0x25 没按下 → 走 "松手" 分支 → held['a'] 初值 0.0 使其判定为
  "早已松手" → 发一个 '.' 并把 held['a'] 设成 now+1e9（永久锁死）→
  轮到 0x41 时 `now - held['a']` 是极大负数，永远不满足发送条件 ⇒ 字母键全部失效。
  而方向键先被处理，所以照常工作。用户实测正是"方向键能用、WASD 不动"。

改法：按**方向**聚合它的所有按键（任一按下即算按住），松手状态单独用布尔记，
不再用 held 时间戳兼职表达"已松手"。
"""
import io

P = 'tools/rr_keyboard.py'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else '\n'

# 1) 映射改成 字符 -> VK 列表
OLD_MAP = '''VK = {
    0x25: "a", 0x41: "a",          # ← / A  -> 左
    0x27: "d", 0x44: "d",          # → / D  -> 右
    0x26: "w", 0x57: "w",          # ↑ / W  -> 上
    0x28: "s", 0x53: "s",          # ↓ / S  -> 下
}
DIRS = {"w", "a", "s", "d"}'''
NEW_MAP = '''# 方向 -> 该方向的所有按键（任一按下即算按住）
#   a=左 d=右 w=上 s=下（板端 UART 协议）
DIR_KEYS = {
    "a": (0x25, 0x41),   # ← / A
    "d": (0x27, 0x44),   # → / D
    "w": (0x26, 0x57),   # ↑ / W
    "s": (0x28, 0x53),   # ↓ / S
}
DIRS = tuple(DIR_KEYS)'''
assert OLD_MAP.replace('\n', CR) in s, 'map'
s = s.replace(OLD_MAP.replace('\n', CR), NEW_MAP.replace('\n', CR), 1)

# 2) 主循环里的方向处理
OLD_LOOP = '''            for vk, ch in VK.items():
                if focused and down(vk):
                    if now - held[ch] > 0.040:      # 40ms 重发 → 板端连续移动
                        b.send(ch.encode())
                        held[ch] = now
                elif held[ch] and now - held[ch] > 0.12:
                    b.send(b".")                     # 立刻停
                    held[ch] = now + 1e9'''
NEW_LOOP = '''            for ch, vks in DIR_KEYS.items():
                pressed = focused and any(down(vk) for vk in vks)
                if pressed:
                    if now - held[ch] > 0.040:       # 40ms 重发 → 板端连续移动
                        b.send(ch.encode())
                        held[ch] = now
                    released[ch] = False
                elif not released[ch]:
                    b.send(b".")                      # 松手：立刻停（板端自身要 ~160ms）
                    released[ch] = True'''
assert OLD_LOOP.replace('\n', CR) in s, 'loop'
s = s.replace(OLD_LOOP.replace('\n', CR), NEW_LOOP.replace('\n', CR), 1)

# 3) released 状态
OLD_INIT = '    held = {k: 0.0 for k in DIRS}      # 方向键：上次发送时间'
NEW_INIT = ('    held = {k: 0.0 for k in DIRS}      # 方向键：上次发送时间\n'
            '    released = {k: True for k in DIRS}  # 方向键：是否已发过“松手”')
assert OLD_INIT.replace('\n', CR) in s, 'init'
s = s.replace(OLD_INIT.replace('\n', CR), NEW_INIT.replace('\n', CR), 1)

io.open(P, 'w', encoding='utf-8', newline='').write(s)
import ast
ast.parse(s)
print('ok: 方向按字符聚合 + released 状态（修 WASD 失效）')
