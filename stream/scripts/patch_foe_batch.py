#!/usr/bin/env python3
"""foe_draw_bullets → sprite_batch APB 批推（替代逐弹 rr_submit_affine）。"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GEN = ROOT / "stream/scripts/gen_foe_soa.py"
t = GEN.read_text()
old = """void foe_draw_bullets(void)
{
    int16_t li;
    for (li = foe_n_live - 1; li >= 0; li--) {
        int i = foe_live_idx[li];
        if (!foe_live_flag[i] || h[i].kind == BATTERY) continue;
        d2_shape((float)h[i].x / (float)FIELD_SCREEN_RATIO,
                 -(float)h[i].y / (float)FIELD_SCREEN_RATIO,
                 h[i].bsize_f, (int)h[i].ang, h[i].cnt,
                 h[i].bshape, h[i].col % BULLET_COLOR_NUM);
    }
}"""
new = """void sp_draw(float sx, float sy, int ang, float scale, int type, int colorIdx, int alpha);
void sp_init_cells(void);
void sp_kick(int n);
void foe_draw_bullets(void)
{
    int16_t li, n = 0;
    static int cells_ready;
    if (!cells_ready) { sp_init_cells(); cells_ready = 1; }
    for (li = foe_n_live - 1; li >= 0; li--) {
        int i = foe_live_idx[li];
        float sx, sy;
        if (!foe_live_flag[i] || h[i].kind == BATTERY) continue;
        sx = 320.0f + ((float)h[i].x / (float)FIELD_SCREEN_RATIO) * 0.75f;
        sy = 240.0f - ((float)h[i].y / (float)FIELD_SCREEN_RATIO) * 0.75f;
        sp_draw(sx, sy, (int)h[i].ang, h[i].bsize_f,
                h[i].bshape, h[i].col % BULLET_COLOR_NUM, 255);
        n++;
    }
    sp_kick(n);
}"""
if old not in t:
    raise SystemExit("foe_draw_bullets block not found")
t = t.replace(old, new, 1)
GEN.write_text(t)
print("patched foe_draw_bullets -> sprite_batch")

# append sp_* to draw2 generator
D2 = ROOT / "stream/scripts/gen_draw2_soa.py"
d = D2.read_text()
if "sp_draw" not in d:
    d += r'''
# 4) sprite_batch APB helpers
text += r"""
#define SB_BASE 0xF8100900u
#ifndef REG
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#endif
void sp_init_cells(void)
{
    int t, c, idx = 0;
    for (t = 0; t < 8; t++) {
        for (c = 0; c < 4; c++) {
            const D2Cell* cell = g_bullet_c[t][c];
            REG(SB_BASE+0x10) = (uint32_t)idx;
            REG(SB_BASE+0x14) = cell ? cell->addr : 0;
            REG(SB_BASE+0x18) = cell ? ((uint32_t)cell->h<<16)|(uint16_t)cell->w : 0;
            REG(SB_BASE+0x1c) = cell ? ((uint32_t)cell->ay<<16)|(uint16_t)cell->ax : 0;
            idx++;
        }
    }
}
void sp_draw(float sx, float sy, int ang, float scale, int type, int colorIdx, int alpha)
{
    const D2Cell* c;
    int ci = colorIdx & 3;
    int32_t sc_fix, inv_fix, cx, cy;
    uint32_t cell_id;
    if (type < 0 || type > 7 || scale == 0.0f) return;
    c = g_bullet_c[type][ci];
    if (!c) return;
    cell_id = (uint32_t)(type * 4 + ci);
    sc_fix = (int32_t)(scale * 65536.0f);
    inv_fix = (int32_t)(65536.0f / scale);
    cx = (int)(sx + (sx < 0 ? -0.5f : 0.5f));
    cy = (int)(sy + (sy < 0 ? -0.5f : 0.5f));
    REG(SB_BASE+0x20) = (uint32_t)cx;
    REG(SB_BASE+0x24) = (uint32_t)cy;
    REG(SB_BASE+0x28) = (uint32_t)(ang & 1023);
    REG(SB_BASE+0x2c) = (uint32_t)sc_fix;
    REG(SB_BASE+0x30) = (uint32_t)inv_fix;
    REG(SB_BASE+0x34) = cell_id | ((uint32_t)alpha << 8);
    REG(SB_BASE+0x38) = 0;
}
void sp_kick(int n)
{
    REG(SB_BASE+0x40) = g_fb;
    REG(SB_BASE+0x0c) = (uint32_t)n;
    REG(SB_BASE+0x04) = 1;
}
"""
'''
    D2.write_text(d)
    print("added sp_* to draw2")
else:
    print("sp_* already in draw2")
