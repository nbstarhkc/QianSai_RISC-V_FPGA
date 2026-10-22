/* frag_sim.c — frag.c 的逐条移植（碎片：boss 破坏、子弹消散、自机爆炸、激光命中）。
 *
 * 与原版的差别只有数值类型（float → Q16.48）与容器（静态池）。RNG 消耗顺序
 * （randNS/randN 的调用次序与次数）逐条照抄 —— boss 破坏时的碎片会消耗 MT19937，
 * 顺序错了会影响后续所有随机。
 */
#include "frag_sim.h"

#include <string.h>

static Frag g_frag[FRAG_MAX];
uint32_t g_dbg_frag_add, g_dbg_frag_alive;   /* 诊断：生成次数 / 存活数 */
static int  g_fragIdx = FRAG_MAX;
static uint32_t g_active[(FRAG_MAX + 31) / 32];

int frag_next(int first)
{
    unsigned word, bits;
    if (first >= FRAG_MAX) return FRAG_MAX;
    word = (unsigned)first >> 5;
    bits = g_active[word] & (0xffffffffu << (first & 31));
    for (;;) {
        if (bits) return (int)(word * 32u + (unsigned)__builtin_ctz(bits));
        if (++word == (FRAG_MAX + 31) / 32) return FRAG_MAX;
        bits = g_active[word];
    }
}

/* frag.c: fragColors[][3] */
static const int fragColors[8][3] = {
    { 100, 255, 100 }, { 240, 240, 240 },
    { 240, 240, 120 }, { 255, 255, 255 },
    { 128, 128, 128 }, { 255, 255, 255 },
    { 100, 100, 255 }, { 220, 220, 200 },
};

static fix_t QF(double v) { return (fix_t)(v * 281474976710656.0); }

/* ---- 整数替代（板端 double = 软浮点，每次库调用 ~2k 周期；爆炸一帧要几百次）---- */
/* v / FIELD_SCREEN_RATIO 的 Q16.48，向零截断。与 (fix_t)((double)v/10000.0 * 2^48)
 * 在 v 为整数时逐位一致（double 的商是正确舍入的 53 位，×2^48 截断后与精确有理数
 * 截断只可能在 2^-53 相对误差处差 1 个最低位——碎片是随机碎屑，视觉无差别）。 */
static inline fix_t qf_ratio(int v)
{
    int64_t q = v / FIELD_SCREEN_RATIO;
    int r = v % FIELD_SCREEN_RATIO;
    return (fix_t)(q * 281474976710656LL)
         + (fix_t)((int64_t)r * 281474976710656LL / FIELD_SCREEN_RATIO);
}

/* t / QF(256.0)，round-half-away-from-zero —— 与 bml_f_div(t, QF(256.0)) 同式：
 * bml_f_div = (|t|<<48 + 128<<48) / (256<<48) 截断 = (|t|+128)>>8。 */
static inline fix_t fix_div256(int64_t t)
{
    return (t >= 0) ? ((t + 128) >> 8) : -(((-t) + 128) >> 8);
}

/* get_distance_float 的整数等价（八方向近似，无开方；float 版对整数输入精确） */
static inline int dist_oct(int x, int y)
{
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    return (ax > ay) ? ax + (ay >> 1) : ay + (ax >> 1);
}

void frag_init(void)
{
    int i;
    for (i = 0; i < FRAG_MAX; i++) g_frag[i].cnt = 0;
    g_fragIdx = FRAG_MAX;
    memset(g_active, 0, sizeof(g_active));
}

int frag_alive(void)
{
    int i, n = 0;
    for (i = frag_next(0); i < FRAG_MAX; i = frag_next(i + 1)) n++;
    return n;
}

const Frag* frag_pool(void) { return g_frag; }

static Frag* alloc_frag(void)
{
    int i;
    for (i = 0; i < FRAG_MAX; i++) {
        g_fragIdx--; if (g_fragIdx < 0) g_fragIdx = FRAG_MAX - 1;
        if (g_frag[g_fragIdx].cnt <= 0) break;
    }
    if (i >= FRAG_MAX) return NULL;
    g_active[(unsigned)g_fragIdx >> 5] |= 1u << (g_fragIdx & 31);
    return &g_frag[g_fragIdx];
}

/* frag.c: addLineFragFloat（x/y/z 是世界单位，mx/my/mz 是 1/10000 单位的速度） */
static void add_line_frag_float(fix_t x, fix_t y, fix_t z, int mx, int my, int mz,
                                fix_t width, int d1, int cp, int cnt)
{
    Frag* fr = alloc_frag();
    int i;
    if (!fr) return;
    fr->x = x; fr->y = y; fr->z = z;
    fr->mx = qf_ratio(mx);
    fr->my = qf_ratio(my);
    fr->mz = qf_ratio(mz);
    fr->width = width;
    fr->d1 = d1; fr->d2 = 0;
    fr->md1 = randNS(5); fr->md2 = randNS(5);
    for (i = 0; i < FRAG_COLOR_NUM; i++) {
        fr->r[i] = fragColors[cp + i][0];
        fr->g[i] = fragColors[cp + i][1];
        fr->b[i] = fragColors[cp + i][2];
    }
    fr->cp = cp;
    fr->cnt = cnt;
}

/* frag.c: addLineFrag（整数位置，1/10000 单位） */
static void add_line_frag(int x, int y, int z, int mx, int my, int mz,
                          int width, int d1, int cp, int cnt)
{
    Frag* fr = alloc_frag();
    int i;
    if (!fr) return;
    fr->x = qf_ratio(x);
    fr->y = qf_ratio(y);
    fr->z = qf_ratio(z);
    fr->mx = qf_ratio(mx);
    fr->my = qf_ratio(my);
    fr->mz = qf_ratio(mz);
    fr->width = qf_ratio(width);
    fr->d1 = d1; fr->d2 = 0;
    fr->md1 = randNS(32); fr->md2 = randNS(32);
    for (i = 0; i < FRAG_COLOR_NUM; i++) {
        fr->r[i] = fragColors[cp + i][0];
        fr->g[i] = fragColors[cp + i][1];
        fr->b[i] = fragColors[cp + i][2];
    }
    fr->cp = cp;
    fr->cnt = cnt;
}

void frag_add_boss(fix_t x, fix_t y, fix_t z, fix_t width, int d)
{
    g_dbg_frag_add++;
    add_line_frag_float(x, y, z, randNS(1024), randNS(1024), randNS(1024),
                        width, d, 2, 52 + randN(20));
}

/* frag.c: addLineFragOfs —— 把形状的一条边变成碎片线段（含旋转与中点） */
void frag_add_line_ofs(fix_t x, fix_t y, fix_t ox1, fix_t oy1, fix_t ox2, fix_t oy2,
                       int d, int mx, int my)
{
    fix_t cx, cy, ox, oy, lw;
    int ld;
    int iox, ioy, iox1, ioy1, iox2, ioy2;
    ox = (ox1 + ox2) / 2; oy = (oy1 + oy2) / 2;
    d = -d; d &= 1023;
    /* 旋转 mat2：bml_f_mul(ox, sctbl<<48) 精确等于 ox*sctbl（sctbl 是整数表值），
     * 再 QF(256) 除法就是半进位右移 8。 */
    cx = fix_div256((int64_t)ox * sctbl_shared(d + 256) - (int64_t)oy * sctbl_shared(d)) + x;
    cy = fix_div256((int64_t)ox * sctbl_shared(d) + (int64_t)oy * sctbl_shared(d + 256)) + y;
    iox1 = (int)((ox1 - ox2) >> 40);   /* (int)((ox1-ox2)*256) 的定点等价 */
    ioy1 = (int)((oy1 - oy2) >> 40);
    ld = (get_deg(iox1, ioy1) + d) & 1023;
    iox = (int)((ox2 - ox1) >> 40);
    ioy = (int)((oy2 - oy1) >> 40);
    lw = (fix_t)dist_oct(iox, ioy) * (FIX_ONE / 512);      /* = QF(dist/2.0)，精确 */
    add_line_frag_float(cx, cy, 0, mx, -my, -randN(1024) - 1024, lw, ld, 4, 24 + randN(16));
}

void frag_add_shape(fix_t x, fix_t y, fix_t size, int d, int cnt, int type, int mx, int my)
{
    fix_t sz, sz2;
    int sd;
    switch (type) {
    case -1:
        sz = size / 2;
        frag_add_line_ofs(x, y, -sz, 0, 0, sz, d, mx, my);
        break;
    case 0:
        sz = size / 2;
        frag_add_line_ofs(x, y, -sz, -sz, sz, -sz, d, mx, my);
        frag_add_line_ofs(x, y, sz, -sz, 0, size, d, mx, my);
        frag_add_line_ofs(x, y, 0, size, -sz, -sz, d, mx, my);
        break;
    case 1:
        sz = size / 2;
        sd = (cnt * 23) & 1023;
        frag_add_line_ofs(x, y, 0, -size, sz, 0, sd, mx, my);
        frag_add_line_ofs(x, y, sz, 0, 0, size, sd, mx, my);
        frag_add_line_ofs(x, y, 0, size, -sz, 0, sd, mx, my);
        frag_add_line_ofs(x, y, -sz, 0, 0, -size, sd, mx, my);
        break;
    case 2:
        sz = size / 4; sz2 = size / 3 * 2;
        frag_add_line_ofs(x, y, -sz, -sz2, sz, -sz2, d, mx, my);
        frag_add_line_ofs(x, y, sz, -sz2, sz, sz2, d, mx, my);
        frag_add_line_ofs(x, y, sz, sz2, -sz, sz2, d, mx, my);
        frag_add_line_ofs(x, y, -sz, sz2, -sz, -sz2, d, mx, my);
        break;
    case 3:
        sz = size / 2;
        sd = (cnt * 37) & 1023;
        frag_add_line_ofs(x, y, -sz, -sz, sz, -sz, sd, mx, my);
        frag_add_line_ofs(x, y, sz, -sz, sz, sz, sd, mx, my);
        frag_add_line_ofs(x, y, sz, sz, -sz, sz, sd, mx, my);
        frag_add_line_ofs(x, y, -sz, sz, -sz, -sz, sd, mx, my);
        break;
    case 4:
        sz = size / 2;
        sd = (cnt * 53) & 1023;
        frag_add_line_ofs(x, y, -sz / 2, -sz, sz / 2, -sz, sd, mx, my);
        frag_add_line_ofs(x, y, sz / 2, -sz, sz, -sz / 2, sd, mx, my);
        frag_add_line_ofs(x, y, sz, -sz / 2, sz, sz / 2, sd, mx, my);
        frag_add_line_ofs(x, y, sz, sz / 2, -sz / 2, sz, sd, mx, my);
        frag_add_line_ofs(x, y, -sz / 2, sz, -sz, sz / 2, sd, mx, my);
        frag_add_line_ofs(x, y, -sz, sz / 2, -sz, -sz / 2, sd, mx, my);
        break;
    case 5:
        sz = size * 2 / 3; sz2 = size / 5;
        frag_add_line_ofs(x, y, -sz, -sz + sz2, sz, -sz + sz2, d, mx, my);
        frag_add_line_ofs(x, y, sz, -sz + sz2, 0, sz + sz2, d, mx, my);
        frag_add_line_ofs(x, y, 0, sz + sz2, -sz, -sz + sz2, d, mx, my);
        break;
    case 6:
        sz = size / 2;
        sd = (cnt * 13) & 1023;
        frag_add_line_ofs(x, y, -sz, -sz, 0, -sz, sd, mx, my);
        frag_add_line_ofs(x, y, 0, -sz, sz, 0, sd, mx, my);
        frag_add_line_ofs(x, y, sz, 0, sz, sz, sd, mx, my);
        frag_add_line_ofs(x, y, sz, sz, 0, sz, sd, mx, my);
        frag_add_line_ofs(x, y, 0, sz, -sz, 0, sd, mx, my);
        frag_add_line_ofs(x, y, -sz, 0, -sz, -sz, sd, mx, my);
        break;
    }
}

void frag_add_laser(int x, int y, int width)
{
    int wd = width / 4;
    int i;
    int lx = x - width / 4 * 3;
    for (i = 0; i < 4; i++, lx += width / 2) {
        add_line_frag(lx, y, 0, randNS(512), 512 + randN(512), randNS(256),
                      wd, 256, 0, 10 + randN(10));
        add_line_frag(lx, y, 0, randNS(512), 512 + randN(512), randNS(256),
                      wd, 0, 0, 10 + randN(10));
    }
}

void frag_add_ship(fix_t x, fix_t y)
{
    g_dbg_frag_add++;
    int i, d, s;
    for (i = 0; i < 80; i++) {
        d = randN(1024);
        s = randN(128) + 128;
        add_line_frag_float(x, y, 0,
                            (sctbl_shared(d) * s) >> 6,
                            (sctbl_shared(d + 256) * s) >> 6,
                            randNS(1024),
                            ((fix_t)1 << 47), -d & 1023, 0, 24 + randN(12));  /* QF(0.5) 常量，避免板端软双精度 */
    }
}

void frag_move(void)
{
    int i;
    /* Ascending slot order is identical to the former pool scan. Allocation
     * and RNG consumption are unchanged; empty cache lines are no longer read. */
    for (i = frag_next(0); i < FRAG_MAX; i = frag_next(i + 1)) {
        Frag* fr = &g_frag[i];
        if (fr->cnt <= 0) continue;
        fr->x += fr->mx;
        fr->y += fr->my;
        fr->z += fr->mz;
        fr->d1 = (fr->d1 + fr->md1) & 1023;
        fr->d2 = (fr->d2 + fr->md2) & 1023;
#ifndef FRAG_PROBE_IMMORTAL
        fr->cnt--;
#endif
        if (fr->cnt <= 0) g_active[(unsigned)i >> 5] &= ~(1u << (i & 31));
    }
    {   static uint32_t n; int a = 0;
        for (i = frag_next(0); i < FRAG_MAX; i = frag_next(i + 1)) if (g_frag[i].cnt > 0) a++;
        g_dbg_frag_alive = (uint32_t)a;
        if (++n >= 60) { n = 0;
            { extern uint32_t g_fr_call,g_fr_w0,g_fr_zc,g_fr_scr,g_fr_nocell,g_fr_emit;
              extern uint32_t g_seg_in,g_seg_rej,g_seg_ok,g_seg_fail;
              { extern uint32_t g_line_call,g_line_nocell,g_line_cull,g_line_short;
                printf("[frs] add=%u alive=%d draw=%u emit=%u line=%u/nocell%u/cull%u/short%u seg=%u/ok%u/fail%u\n",
                     g_dbg_frag_add, a, g_fr_call, g_fr_emit,
                     g_line_call, g_line_nocell, g_line_cull, g_line_short,
                     g_seg_in, g_seg_ok, g_seg_fail);
                g_line_call=g_line_nocell=g_line_cull=g_line_short=0; }
              g_seg_rej=0;
              g_fr_call=g_fr_w0=g_fr_zc=g_fr_scr=g_fr_nocell=g_fr_emit=0;
              g_seg_in=g_seg_rej=g_seg_ok=g_seg_fail=0; }
            g_dbg_frag_add = 0;
        }
    }
}
