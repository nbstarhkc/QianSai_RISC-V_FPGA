/* entity_soa.h — 五款共用实体热字段 SoA 包（值/顺序语义不变）
 *
 * Kit/Shmup/QB/ECS/rRootage 的池仍用原 struct；热扫描改走这些平行数组。
 * 冷字段（名字、脚本、图集索引）不进包。
 */
#ifndef ST_ENTITY_SOA_H
#define ST_ENTITY_SOA_H

#include "stream_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* rRootage Frag 热字段（move/draw 每帧摸的） */
typedef struct FragSoa {
    fix_t x[512], y[512], z[512];
    fix_t mx[512], my[512], mz[512];
    fix_t width[512];
    int32_t d1[512], d2[512], md1[512], md2[512];
    int32_t cnt[512];
    int32_t cp[512];
    u8 live[512];
    int16_t live_idx[512];
    int16_t n_live;
} FragSoa;

/* rRootage Shot（IKA/GW 自机弹）热字段 */
typedef struct ShotSoa {
    float x[64], y[64], mx[64], my[64], d[64];
    float width[64], height[64];
    int32_t cnt[64], color[64];
    u8 live[64];
    int16_t live_idx[64];
    int16_t n_live;
} ShotSoa;

void st_frag_soa_init(FragSoa* f);
int  st_frag_soa_add(FragSoa* f);
void st_frag_soa_kill(FragSoa* f, int slot);

void st_shot_soa_init(ShotSoa* s);
int  st_shot_soa_add(ShotSoa* s);
void st_shot_soa_kill(ShotSoa* s, int slot);

#ifdef __cplusplus
}
#endif
#endif
