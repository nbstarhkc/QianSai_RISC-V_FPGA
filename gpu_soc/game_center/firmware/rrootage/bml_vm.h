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
 *
 * 布局（D$ 4 KiB/1-way，每逻辑步逐颗子弹扫）：
 *   BmlImpl  只放 idle/move 每步必碰的热字段 + 命令游走小数组，压进 1–2 条
 *            cache line；纯 idle（act==NULL 且 has_* 全 0）只摸开头 ~28 B。
 *   BmlCold  放 params / spd-dir 状态 / 四组 LinearFunc ramp / 调用栈。
 *            idle 不摸；has_* 置位时 bml_changes 才进冷区取 ramp（热+冷 = 2 线）。
 *   Cmd 里 impls[4] 因此是 4×~72 B 连续热区，而不是 4×~300 B 冷热交错。
 */
#ifndef BML_VM_H
#define BML_VM_H

#include <stdint.h>
#include "bml_format.h"

typedef int64_t fix_t;
#define FIX_SHIFT 48
#define FIX_ONE   ((fix_t)1 << FIX_SHIFT)

/* LinearFunc 的 gradient 类型：与 rr_wide.h 的 rr_wide 一致（板端 double，
 * PC 端 __int128），这里单独 typedef 以免 bml_vm.h 依赖 rr_wide.h。 */
#ifdef RR_BOARD
typedef double bml_grad_t;
#else
typedef __int128 bml_grad_t;
#endif

#define BML_NULL        0xFFFFFFFFu
#define BML_MAX_NODES   512
#define BML_MAX_FNODES  512
/* 2026-09-26 压缩（RRBD 板上直方图 + tools/bml_stack_static.py 静态分析印证）：
 * 全部 68 个程序静态 ref 链/repeat 嵌套 ≤2、零递归，板上 600 步压测 rd/rp 直方图
 * 深度 ≥3 出现 0 次；nn 静态与动态最大均为 4（nn[5..] = 0）。定长 16/8 是
 * BmlCold 1,720 B/弹里 74% 的浪费来源。若未来弹幕程序超界，RRBD 的 rd[3..]/
 * rp[3..]/nn[5..] 槽会变成非零哨兵，run_ref/run_repeat 仍按溢出截断保行为。 */
#define BML_MAX_PARAMS  4
#define BML_MAX_STACK   4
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
    const uint16_t*  flat_entries; /* entry 表：流偏移（0xFFFF=无公式） */
    const uint8_t*   flat;       /* 本程序扁平段基址 = entry 表 */
    const uint8_t*   flat_stream;/* 扁平指令流基址 = flat + 2×nodeCount */
    const uint16_t*  flat_orig;  /* RR_FLAT_VERIFY: 原始 fpool 索引表（正常版 NULL） */
    const uint8_t*   blob;
    int              length;
    /* O(1) sibling walk (filled by bml_parse). 64 nodes is enough for every
       baked barrage (measured max 36). */
    uint32_t*        next_sib;
} BmlParser;
/* Current game tick; foe_move_all publishes it so bml_impl_run need not
   bounce through a function pointer every impl every frame. */
extern int g_bml_turn;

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

/* LinearFunc<int,double> changeDir_/changeSpeed_/accelx_/accely_
 * 定点化：保留 (firstX,lastX,firstY,lastY)，求值时算
 * firstY + (lastY-firstY)*(x-firstX)/(lastX-firstX)（64 位中间值），
 * 与原版 double 语义最接近且无中间精度损失。
 * *_g = 该段的 gradient，在设段时算一次（原版 LinearFunc 也是构造时就算好
 * gradient_）：每帧求值不再做 int64→double 软件转换和 fdiv。 */
typedef struct BmlRamp {
    int   firstX, lastX;
    fix_t firstY, lastY;
    bml_grad_t g;
} BmlRamp;

/* Hot record: idle/move path of bml_impl_run touches only this. Keep the
   per-tick fields in the first ~28 bytes so a pure-idle bullet costs one
   cache line; the node[] walk is only loaded when act != BML_NULL. */
typedef struct BmlImpl {
    uint8_t has_changeDir, has_changeSpeed, has_accelx, has_accely;
    int      end;
    uint32_t act;
    int      actTurn;
    int      endTurn;
    const BmlParser* parser;
    BmlRunner* runner;

    uint32_t node[BML_MAX_ACTIONS];
    int      node_count;
    int      actIte;

    /* Cold sibling: params / spd-dir / ramps / stacks. bml_impl_run's idle
       path never touches it, so it must not share BmlImpl's cache lines. */
    struct BmlCold* cold;
} BmlImpl;

/* 仅用于 RRSZ 打印与历史口径。2026-09-26 (十五) 的 params 热区池实验（独立
   40B 连续数组 + impl.hot 指针）同轨迹 A/B 实测 fx 只 −2.6%，而 foe_mx +2.8%、
   s0 扫描 +16%（impl 72→76 伤 idle 步进）——净负，已回退。params 行本来就被
   ref push/pop 的全量 memcpy 拉热，fx 的 700 周期大头在 fpool 递归与 Q16.48
   软件乘除，不在 params 读。 */
typedef struct BmlHot {
    fix_t params[BML_MAX_PARAMS];
    int   nparams;
} BmlHot;

typedef struct BmlCold {
    /* fire / direction state — only during fire/set_speed/set_direction */
    uint8_t spd_valid, dir_valid, prevSpd_valid, prevDir_valid;
    fix_t   spd, dir, prevSpd, prevDir;

    /* ramps — only while the matching has_* is set */
    BmlRamp cd, cs, ax, ay;

    /* formula params — only during ref/param eval */
    fix_t    params[BML_MAX_PARAMS];
    int      nparams;

    /* stacks — only during ref/repeat; never on idle/move */
    BmlRepeat   repeatStack[BML_MAX_STACK];
    int         repeatTop;
    BmlRefEntry refStack[BML_MAX_STACK];
    int         refTop;
    int         depth;
} BmlCold;

void bml_impl_init(BmlImpl* im, BmlCold* cold, const BmlParser* p,
                   BmlRunner* r, const BmlState* st);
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
