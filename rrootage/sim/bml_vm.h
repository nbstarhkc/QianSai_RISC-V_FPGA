/* bml_vm.h — 定点（Q16.16）BulletML 运行时。
 *
 * 语义逐条复刻自原版 bulletmlrunnerimpl.cpp / bulletmlrunner.cpp / formula.h /
 * bulletmltree.cpp（见 sim/ref/bulletml/，与 vendor 的 libbulletml.a 同源），
 * 只把 double 换成 Q16.16 定点，并去掉 all dynamic allocation。
 *
 * 数值约定：
 *   fix_t = int64_t，Q16.48（16 位整数 + 48 位小数）。为什么不是 Q16.16：
 *   $rand 的 Q16.16 表示误差 ~1.5e-5，被公式放大（如 `10+$rand*30`）后会让
 *   (int) 截断在整数边界翻转 —— 实测 68 个 barrage 里有若干会因此时序错位，
 *   且这种翻转率无法接受。Q16.48 的表示误差 ~3.6e-15，翻转概率降到 ~1e-10，
 *   同时对 360/term 等大值仍有足够的整数范围（±32768）。
 *   转换到整数一律用 (x / FIX_ONE)（向零截断），不用 >>（对负数是向 -inf）。
 *   乘除用 __int128 中间值 + 向零截断（见 bml_f_mul/bml_f_div）。
 *
 * 内存：全部静态容量（实测 68 个 barrages 的上限：36 节点 / 40 公式 /
 *   3 个 param / 2 个 top action）。
 */
#ifndef BML_VM_H
#define BML_VM_H

#include <stdint.h>
#include "bml_format.h"

typedef int64_t fix_t;
#define FIX_SHIFT 48
#define FIX_ONE   ((fix_t)1 << FIX_SHIFT)

#define BML_NULL        0xFFFFFFFFu
#define BML_MAX_NODES   512
#define BML_MAX_FNODES  512
#define BML_MAX_PARAMS  8
#define BML_MAX_STACK   16
#define BML_MAX_ACTIONS 8

/* ---------------- 数值 ---------------- */
fix_t bml_f_mul(fix_t a, fix_t b);
fix_t bml_f_div(fix_t a, fix_t b);
fix_t bml_f_abs(fix_t a);
int   bml_f_to_int(fix_t a);            /* 向零截断，等价 (int)double */

/* ---------------- 解析后的 barrage ---------------- */
typedef struct BmlParser {
    const BmlHeader* hdr;
    const BmlNode*   nodes;
    const uint32_t*  children;
    const uint32_t*  bulletRef;
    const uint32_t*  actionRef;
    const uint32_t*  fireRef;
    const uint32_t*  topActions;
    const BmlFNode*  fpool;
    const uint8_t*   blob;
    int              length;
} BmlParser;

/* 载入并校验二进制；返回 0 成功，负数为错误码 */
int bml_parse(BmlParser* p, const uint8_t* blob, int length);

/* ---------------- 游戏侧接口 ---------------- */
struct BmlRunner;
struct BmlImpl;

typedef struct BmlState {
    uint32_t nodes[BML_MAX_ACTIONS];    /* createBullet 的初始 action 列表 */
    int      node_count;
    fix_t    params[BML_MAX_PARAMS];
    int      nparams;
} BmlState;

typedef struct BmlRunner {
    void* user;
    fix_t (*get_bullet_direction)(struct BmlRunner*);
    fix_t (*get_aim_direction)(struct BmlRunner*);
    fix_t (*get_bullet_speed)(struct BmlRunner*);
    fix_t (*get_default_speed)(struct BmlRunner*);
    fix_t (*get_rank)(struct BmlRunner*);
    fix_t (*get_rand)(struct BmlRunner*);
    int   (*get_turn)(struct BmlRunner*);
    void  (*create_simple_bullet)(struct BmlRunner*, fix_t direction, fix_t speed);
    void  (*create_bullet)(struct BmlRunner*, const BmlState* state,
                           fix_t direction, fix_t speed);
    void  (*do_vanish)(struct BmlRunner*);
    void  (*do_change_direction)(struct BmlRunner*, fix_t d);
    void  (*do_change_speed)(struct BmlRunner*, fix_t s);
    void  (*do_accel_x)(struct BmlRunner*, fix_t ax);
    void  (*do_accel_y)(struct BmlRunner*, fix_t ay);
    fix_t (*get_bullet_speed_x)(struct BmlRunner*);
    fix_t (*get_bullet_speed_y)(struct BmlRunner*);
} BmlRunner;

typedef struct BmlRefEntry {
    uint32_t node;
    fix_t    params[BML_MAX_PARAMS];
    int      nparams;
} BmlRefEntry;

typedef struct BmlRepeat {
    int      ite, end;
    uint32_t act;
} BmlRepeat;

typedef struct BmlImpl {
    const BmlParser* parser;
    BmlRunner* runner;

    uint32_t node[BML_MAX_ACTIONS];
    int      node_count;
    int      actIte;
    uint32_t act;

    fix_t    params[BML_MAX_PARAMS];
    int      nparams;

    int actTurn, endTurn;
    int end;

    /* Validatable<double> spd_, dir_, prevSpd_, prevDir_ */
    uint8_t spd_valid, dir_valid, prevSpd_valid, prevDir_valid;
    fix_t   spd, dir, prevSpd, prevDir;

    /* LinearFunc<int,double> changeDir_/changeSpeed_/accelx_/accely_
     * 定点化：保留 (firstX,lastX,firstY,lastY)，求值时算
     * firstY + (lastY-firstY)*(x-firstX)/(lastX-firstX)（64 位中间值），
     * 与原版 double 语义最接近且无中间精度损失。 */
    uint8_t has_changeDir, has_changeSpeed, has_accelx, has_accely;
    int   cd_firstX, cd_lastX;   fix_t cd_firstY, cd_lastY;
    int   cs_firstX, cs_lastX;   fix_t cs_firstY, cs_lastY;
    int   ax_firstX, ax_lastX;   fix_t ax_firstY, ax_lastY;
    int   ay_firstX, ay_lastX;   fix_t ay_firstY, ay_lastY;

    BmlRepeat  repeatStack[BML_MAX_STACK];
    int        repeatTop;
    BmlRefEntry refStack[BML_MAX_STACK];
    int        refTop;

    int depth;                   /* 仅诊断用：createBullet 层数 */
} BmlImpl;

void bml_impl_init(BmlImpl* im, const BmlParser* p, BmlRunner* r,
                   const BmlState* st);
void bml_impl_run(BmlImpl* im);
int  bml_impl_is_end(const BmlImpl* im);

/* 节点访问辅助（driver 也可能需要） */
static inline const BmlNode* bml_node(const BmlParser* p, uint32_t i)
{
    return &p->nodes[i];
}
static inline uint32_t bml_childat(const BmlParser* p, const BmlNode* n, int k)
{
    return p->children[n->firstChild + k];
}
uint32_t bml_get_child(const BmlParser* p, uint32_t node, int name);
uint32_t bml_next(const BmlParser* p, uint32_t node);

#endif /* BML_VM_H */
