# -*- coding: utf-8 -*-
"""P0-1 软件侧 + P0-3（CPU 侧剔除）。

① RTL 能力位：0xa4 加 bit3 = 门铃队列；硬件修订号 0xac 26091502 → 26091503。
② rr_board.c：缓存能力位；blit2_ring_submit 里"新 RTL 不空等 idle，只确认没有排队批"，
   旧 RTL 仍走 ring_wait_idle（两者配对，避免旧位流丢批）。
③ draw2_sim.c emit_line_c：出屏剔除前置到 sqrt/分段/bbox 之前；分段循环里逐段剔除。
   板上实测爆炸帧 1024 次 emit_cell 里 896 次是"算完 bbox 才发现出界"，boss 段 5.2ms/帧
   也主要是这条浮点路径 —— 先把明显出屏的挡掉，不动可见部分。
"""
import io

# ---------- ① RTL ----------
for p in ('board/rtl/blit_dma_v2.v', 'rtl/blit_dma_v2.v'):
    s = io.open(p, encoding='utf-8', newline='').read().replace('\r\n', '\n')
    o1 = "  16'ha4: prdata=32'h7; // implemented extension capabilities"
    n1 = "  16'ha4: prdata=32'hf; // bit3 = doorbell queue (accept queue_go while busy)"
    o2 = "  16'hac: prdata=32'h26091502; // hardware build revision"
    n2 = "  16'hac: prdata=32'h26091503; // hardware build revision (+doorbell queue)"
    assert o1 in s and o2 in s, p
    s = s.replace(o1, n1, 1).replace(o2, n2, 1)
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
    print('ok RTL', p)

# ---------- ② 软件：能力位 + 不空等 ----------
p = 'firmware/rr_board.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else '\n'


def rep(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


rep("""        blit2_ext_features=RR_EXT_FEATURES & blit2_hal_read(BLIT2_APB_BASE+0xa4u);""",
    """        blit2_caps = blit2_hal_read(BLIT2_APB_BASE+0xa4u);
        blit2_ext_features=RR_EXT_FEATURES & blit2_caps;""", '缓存能力位')

rep("""static uint32_t g_ring_base[2] = { RR_DESC_BASE, RR_DESC_BASE + RR_RING_SIZE * 80u };""",
    """static uint32_t g_ring_base[2] = { RR_DESC_BASE, RR_DESC_BASE + RR_RING_SIZE * 80u };
/* RTL 能力位（0xa4）：bit3 = 门铃队列（忙时也能提交）→ 提交前不必自旋等引擎空闲。
 * 旧位流没有这一位，软件必须回退到 ring_wait_idle()，否则批会被丢掉。 */
static uint32_t blit2_caps;""", 'blit2_caps 声明')

rep("""    blit2_hal_barrier();                      /* 描述符先落到 DDR */
    ring_wait_idle();                         /* 门铃需要 !busy（带看门狗） */""",
    """    blit2_hal_barrier();                      /* 描述符先落到 DDR */
    if (blit2_caps & 8u) {
        /* 新 RTL：门铃可排队 —— 不等引擎画完，只确认"没有第二个排队批"（环纪律保证
         * 同一时刻最多 1 个 pending；若真命中就等它被取走，带看门狗）。 */
        uint32_t t0 = blit2_hal_tick();
        while (blit2_hal_read(BLIT2_APB_BASE + BL2_STATUS) & 0x10u) {
            if ((uint32_t)(blit2_hal_tick() - t0) > 200000000u) break;   /* 2s 兜底 */
        }
    } else {
        ring_wait_idle();                     /* 旧 RTL：门铃需要 !busy（带看门狗） */
    }""", '提交不等 idle')

io.open(p, 'w', encoding='utf-8', newline='').write(s)

# ---------- ③ draw2_sim.c：线段剔除 ----------
p = 'sim/draw2_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else '\n'

old = """static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)
{
    float dx = x2 - x1, dy = y2 - y1, L = sqrtf(dx * dx + dy * dy);
    float ux, uy, k;
    int nseg, i;
    g_n_line++;
    if (!c || L < 0.5f) return;"""
new = """static void emit_line_c(const D2Cell* c, float x1, float y1, float x2, float y2, int alpha)
{
    float dx, dy, L;
    float ux, uy, k;
    int nseg, i;
    g_n_line++;
    if (!c) return;
    {   /* 出屏剔除放在 sqrt/分段/bbox 之前：整条线（含贴图高度方向的最大延伸）都在屏外
         * 就直接丢。板上实测爆炸帧 1024 次 emit_cell 有 896 次是算完 bbox 才判出界。 */
        float pad = (float)c->h + 4.0f;
        float lo_x = (x1 < x2 ? x1 : x2) - pad, hi_x = (x1 < x2 ? x2 : x1) + pad;
        float lo_y = (y1 < y2 ? y1 : y2) - pad, hi_y = (y1 < y2 ? y2 : y1) + pad;
        if (hi_x < 0.0f || lo_x > (float)FB_W || hi_y < 0.0f || lo_y > (float)FB_H) return;
    }
    dx = x2 - x1; dy = y2 - y1; L = sqrtf(dx * dx + dy * dy);
    if (L < 0.5f) return;"""
assert old.replace('\n', CR) in s, 'line cull'
s = s.replace(old.replace('\n', CR), new.replace('\n', CR), 1)

old2 = """        if (v1 - v0 < 1) v1 = v0 + 1;
        if (v1 > c->h) v1 = c->h;
        if (v0 >= v1) continue;"""
new2 = """        if (v1 - v0 < 1) v1 = v0 + 1;
        if (v1 > c->h) v1 = c->h;
        if (v0 >= v1) continue;
        {   /* 分段后逐段剔除：该段整体在屏外（含贴图高度方向的延伸）就跳过，不建命令 */
            float pad = (float)c->h + 4.0f;
            if ((sx1 < -pad && sx2 < -pad) || (sx1 > (float)FB_W + pad && sx2 > (float)FB_W + pad) ||
                (sy1 < -pad && sy2 < -pad) || (sy1 > (float)FB_H + pad && sy2 > (float)FB_H + pad))
                continue;
        }"""
assert old2.replace('\n', CR) in s, 'seg cull'
s = s.replace(old2.replace('\n', CR), new2.replace('\n', CR), 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('  ok: emit_line_c 剔除 + 逐段剔除')
