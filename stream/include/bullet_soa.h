/* bullet_soa.h — 弹体 SoA + dense live
 *
 * 热字段一律平行数组；冷态（脚本/morph 长表）不进本结构。
 * 顺序扫描对 D$ 4K/1-way 友好。speedRank 为 Q16.48（int64）。
 */
#ifndef BULLET_SOA_H
#define BULLET_SOA_H

#include "stream_types.h"

typedef struct BulletSoa {
    int32_t x[ST_MAX_BODY], y[ST_MAX_BODY];
    int32_t px[ST_MAX_BODY], py[ST_MAX_BODY];
    int32_t mx[ST_MAX_BODY], my[ST_MAX_BODY];
    int32_t vx[ST_MAX_BODY], vy[ST_MAX_BODY];
    int32_t d[ST_MAX_BODY], spd[ST_MAX_BODY];
    fix_t   speedRank[ST_MAX_BODY];     /* Q16.48；FIX_ONE = 无缩放 */
    int32_t ang[ST_MAX_BODY];           /* 绘制角 0..1023，mx,my 变化时更新 */
    int32_t cnt[ST_MAX_BODY], cntTotal[ST_MAX_BODY];
    int32_t slowMvCnt[ST_MAX_BODY];
    int32_t xRev[ST_MAX_BODY];          /* +1 / -1 */
    float   size_f[ST_MAX_BODY];
    u8      shape[ST_MAX_BODY];
    u8      color[ST_MAX_BODY];
    u8      kind[ST_MAX_BODY];          /* 0=battery 1=active 2=bullet */
    u8      live[ST_MAX_BODY];

    int16_t live_idx[ST_MAX_BODY];
    int16_t n_live;
    int16_t free_st[ST_MAX_BODY];
    int16_t n_free;
    int32_t seq;
} BulletSoa;

typedef struct SpawnReq {
    int32_t x, y, d, spd;
    int32_t xRev;
    fix_t   speedRank;
    int32_t vx, vy;
    uint8_t shape, color, kind;
    float   size_f;
    int32_t cntTotal;
} SpawnReq;

void st_soa_init(BulletSoa* s);
int  st_soa_spawn(BulletSoa* s);
void st_soa_kill(BulletSoa* s, int slot);
int  st_soa_alive(const BulletSoa* s, int slot);
void st_soa_spawn_from(BulletSoa* s, const SpawnReq* r);

#endif
