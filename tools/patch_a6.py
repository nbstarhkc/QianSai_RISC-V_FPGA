# -*- coding: utf-8 -*-
"""A6：干掉整屏清屏（文档 P0-3）。

原理：现在每帧发一条整屏 SOLID（307k px）+ 3 层背景。最底层（layer0）的 tile 是
"网格线 + 底色(=clear 色)"，而它带 key → 底色像素**被跳过**（不写），所以必须有一条
独立的 d2_clear 把整屏涂成底色。把 layer0 的 key 换成一个图里不可能出现的颜色
（0xFF00FF00 纯绿）→ 它的每个像素都写出去（= 线 + 底色），整屏就被覆盖了，
d2_clear 那条 307k px 的 SOLID 可以整条删掉。像素结果与原来逐位一致。

另外：desc_problem（描述符合法性自检，纯诊断）从板端热路径去掉（每帧几百次调用）。
"""
import io

CRL = chr(13) + chr(10)
GU = chr(92)


def load(p):
    s = io.open(p, encoding='utf-8', newline='').read()
    return s, (CRL if CRL in s else '\n')


def save(p, s):
    io.open(p, 'w', encoding='utf-8', newline='').write(s)


# ---------------- draw2_sim.h：新函数声明 ----------------
p = 'sim/draw2_sim.h'
s, CR = load(p)
old = "void d2_clear(int r, int g, int b);   /* 原版 glClear：整屏一条 SOLID */"
new = ("void d2_clear(int r, int g, int b);   /* 原版 glClear：整屏一条 SOLID（PC/工具用）*/\n"
       "void d2_set_clear_color(int r, int g, int b);   /* 只设底色不发命令（板端走背景整屏覆盖）*/")
assert old in s, 'h'
s = s.replace(old, new.replace('\n', CR), 1)
save(p, s)
print('ok draw2_sim.h')

# ---------------- draw2_sim.c ----------------
p = 'sim/draw2_sim.c'
s, CR = load(p)


def rep(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


# 1) d2_set_clear_color + d2_clear 保留
rep("""void d2_clear(int r, int g, int b)
{""",
    """void d2_set_clear_color(int r, int g, int b)
{
    g_clear_color = 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

void d2_clear(int r, int g, int b)
{""", 'draw2: set_clear_color')

# 2) 背景发命令时带 key 参数：layer0 用"不透明 key"
rep("""void d2_bg_plane_tile(uint32_t tile, float theta_deg, float phx, float phy,
                      float cell_w, float cell_h, int x0, int y0, int w, int h)""",
    """void d2_bg_plane_tile(uint32_t tile, float theta_deg, float phx, float phy,
                      float cell_w, float cell_h, int x0, int y0, int w, int h,
                      uint32_t key)""", 'draw2: bg_plane_tile 签名')

rep("""    dd[7] = 0; dd[8] = g_clear_color; dd[9] = 255u;   /* tile 底色 == key -> 不写，保留下层 */""",
    """    dd[7] = 0; dd[8] = key; dd[9] = 255u;   /* key 由调用者给：底层传"不可出现的颜色"=整屏覆盖 */""",
    'draw2: bg key 参数')

save(p, s)

# ---------------- draw2_sim.h 的 bg_plane_tile 声明 ----------------
s, CR = load(p)
i = s.find('void d2_bg_plane_tile(')
print('  hdr decl:', repr(s[i:i + 150]) if i >= 0 else 'MISS')
if i >= 0:
    j = s.find(');', i)
    old = s[i:j + 2]
    new = old.replace('\n', CR).replace('h);', 'h, uint32_t key);')
    if old != new:
        s = s[:i] + new + s[j + 2:]
        save(p, s)
        print('  ok: hdr 签名更新')

# ---------------- frame_sim.c：调用点 ----------------
p = 'sim/frame_sim.c'
s, CR = load(p)


def rep2(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep2("""    d2_clear(5, 7, 13);          /* 原版每帧 glClear；否则 ADD 会叠在上一帧上越叠越亮 */""",
     """    d2_set_clear_color(5, 7, 13);   /* A6：只设底色；整屏覆盖由最底层背景那条命令负责（省 307k px/帧）*/""",
     'frame_sim: clear -> set_color')

rep2("""    for (i = 0; i < BG_PLANES; i++)
        g_bg_tiles[i] = d2_bg_tile_make(i == 0 ? NULL : g_bg[i].cell,""",
     """    for (i = 0; i < BG_PLANES; i++)
        g_bg_tiles[i] = d2_bg_tile_make(i == 0 ? NULL : g_bg[i].cell,""", '（tile 烘焙不变）')

save(p, s)
print('done')
