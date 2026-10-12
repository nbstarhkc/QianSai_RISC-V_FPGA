/* drawlist.c — 整数屏幕坐标 + 缓存角度
 *
 * 旧路径每帧每弹：
 *   (float)x/10000, get_deg(dx,dy), w2sx 浮点，再 emit 取整。
 * 新路径 move 时更新 ang；draw 只做 s16.16 变换 + 填 DrawItem。
 */
#include "drawlist.h"
#include <math.h>

/* 与 foe_sim.c get_deg 同象限/tantbl 语义（DIV=1024） */
static int16_t s_tantbl[1026];
static int s_tan_ready;

static void st_init_tan(void)
{
    int i, d = 0;
    double od = 6.28 / ST_DIV;
    if (s_tan_ready) return;
    for (i = 0; i < 1024; i++) {
        while ((int)(sin(d * od) / cos(d * od) * 1024.0) < i) d++;
        s_tantbl[i] = (int16_t)d;
    }
    s_tantbl[1024] = s_tantbl[1025] = 128;
    s_tan_ready = 1;
}

static int tantbl_get(int i)
{
    if (i < 0) i = 0;
    if (i > 1025) i = 1025;
    return s_tantbl[i];
}

int st_get_deg(int x, int y)
{
    int tx, ty, f, od, tn;
    if (x == 0 && y == 0) return 512;
    st_init_tan();
    if (x < 0) {
        tx = -x;
        if (y < 0) {
            ty = -y;
            if (tx > ty) { f = 1;  od = ST_DIV * 3 / 4; tn = ty * 1024 / tx; }
            else         { f = -1; od = ST_DIV;        tn = tx * 1024 / ty; }
        } else {
            ty = y;
            if (tx > ty) { f = -1; od = ST_DIV * 3 / 4; tn = ty * 1024 / tx; }
            else         { f = 1;  od = ST_DIV / 2;     tn = tx * 1024 / ty; }
        }
    } else {
        tx = x;
        if (y < 0) {
            ty = -y;
            if (tx > ty) { f = -1; od = ST_DIV / 4; tn = ty * 1024 / tx; }
            else         { f = 1;  od = 0;          tn = tx * 1024 / ty; }
        } else {
            ty = y;
            if (tx > ty) { f = 1;  od = ST_DIV / 4; tn = ty * 1024 / tx; }
            else         { f = -1; od = ST_DIV / 2; tn = tx * 1024 / ty; }
        }
    }
    return (od + tantbl_get(tn) * f) & (ST_DIV - 1);
}

void st_update_ang(BulletSoa* s, int slot)
{
    int dx = s->x[slot] - s->px[slot];
    int dy = s->y[slot] - s->py[slot];
    /* 绘制角与旧 1023-get_deg(x-px,y-py) 相同；仅位置增量变化时才算 */
    if (slot >= 0 && slot < ST_MAX_BODY) {
        /* 每次 move 后增量就是 (mx,my)，与 (x-px,y-py) 一致 */
        s->ang[slot] = 1023 - st_get_deg(dx, dy);
    }
}

/* sx = 320 + (x/10000)*(480/640) = 320 + x*0.75/10000
 * 用 s16.16：sx16 = 320<<16 + x * (0.75/10000) * 65536
 *          = 320<<16 + x * 48 / 10000 * 65536 / 64
 * 一步：sx16 = 320*65536 + (int64)x * 48 * 1024 / 10000
 *   因为 65536/64 = 1024。
 * y 屏幕向上为负：sy = 240 - y*0.75/10000（旧 w2sy，y 已取负传入时是 240 - yw*D2_PX）
 * 旧调用是 w2sy(-y/10000) = 240 - (-y/10000)*D2_PX = 240 + y*D2_PX/10000。
 * 这里对世界 y（向上为正，与 Foe.y 相同）：
 *   sy16 = 240<<16 + (int64)y * 48 * 1024 / 10000
 * 与旧 (float)y/10000 取负后再 w2sy 等价（符号见测试）。
 */
s16p16_t st_w2sx16(int32_t x)
{
    int64_t t = (int64_t)x * 48 * 1024 / ST_FIELD_SCREEN;
    return (s16p16_t)((320 << 16) + t);
}

s16p16_t st_w2sy16(int32_t y)
{
    int64_t t = (int64_t)y * 48 * 1024 / ST_FIELD_SCREEN;
    return (s16p16_t)((240 << 16) + t);
}

void st_drawlist_build(BulletSoa* s, DrawList* out, float nominal[ST_BULLET_TYPES])
{
    int32_t n = s->n_live, i;
    out->n = 0;
    for (i = 0; i < n; i++) {
        int slot = s->live_idx[i];
        DrawItem* it;
        float nom;
        if (s->kind[slot] == 0) continue; /* battery 不画弹 */
        if (out->n >= ST_MAX_BODY) break;
        it = &out->items[out->n++];
        it->sx = st_w2sx16(s->x[slot]);
        it->sy = st_w2sy16(s->y[slot]);
        it->x = s->x[slot];
        it->y = s->y[slot];
        it->size_f = s->size_f[slot];
        it->ang = (int16_t)(s->ang[slot] & 1023);
        nom = nominal[s->shape[slot] % ST_BULLET_TYPES];
        if (nom <= 0.0f) nom = 1.0f;
        it->scale = s->size_f[slot] / nom;
        it->shape = s->shape[slot];
        it->color = s->color[slot];
        it->kind = s->kind[slot];
        it->cnt = s->cnt[slot];
    }
}
