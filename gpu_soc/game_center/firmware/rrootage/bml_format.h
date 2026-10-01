/* bml_format.h — BulletML 二进制 token 流（BMLB）格式，由 tools/bmlc.py 生成。
 *
 * 目标：PC 端一次性编译，运行时零 XML/零字符串解析、零动态分配（RISC-V 侧可直接搬进 DDR）。
 * 所有整数小端。浮点已全部编译成 Q16.16 定点常量。
 *
 * 布局（连续，按顺序）：
 *   BmlHeader
 *   BmlNode     nodeCount 个
 *   u32          children[totalChildren]
 *   u32          bulletRef[bulletRefNum]
 *   u32          actionRef[actionRefNum]
 *   u32          fireRef[fireRefNum]
 *   u32          topActions[topCount]
 *   BmlFNode     formulaCount 个
 *
 * 节点名/类型枚举与 BulletMLNode::Name / Type 逐字一致（见 bulletmltree.h）。
 */
#ifndef BML_FORMAT_H
#define BML_FORMAT_H

#include <stdint.h>

#define BMLB_MAGIC   0x424C4D42u   /* 'BMLB' */
#define BMLB_VERSION 1u

/* BulletMLNode::Name */
enum {
    BML_N_bullet = 0, BML_N_action, BML_N_fire, BML_N_changeDirection,
    BML_N_changeSpeed, BML_N_accel, BML_N_wait, BML_N_repeat, BML_N_bulletRef,
    BML_N_actionRef, BML_N_fireRef, BML_N_vanish, BML_N_horizontal,
    BML_N_vertical, BML_N_term, BML_N_times, BML_N_direction, BML_N_speed,
    BML_N_param, BML_N_bulletml,
    BML_N_nameSize
};

/* BulletMLNode::Type */
enum {
    BML_T_none = 0, BML_T_aim, BML_T_absolute, BML_T_relative, BML_T_sequence,
    BML_T_typeSize
};

/* 公式字节码 op（树形，post-order 无关：lhs/rhs 为池索引） */
enum {
    BML_F_const = 0,   /* constQ16 */
    BML_F_rand,        /* runner->getRand()      */
    BML_F_rank,        /* Variables::rank        */
    BML_F_param,       /* Parameters[id] (id = paramId) */
    BML_F_add,         /* lhs + rhs */
    BML_F_sub,         /* lhs - rhs */
    BML_F_mul,         /* lhs * rhs */
    BML_F_div,         /* lhs / rhs */
    BML_F_neg          /* -lhs  (Formula::setHeadSub) */
};

#pragma pack(push, 1)
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t nodeCount;
    uint32_t topCount;
    uint32_t bulletRefNum;
    uint32_t actionRefNum;
    uint32_t fireRefNum;
    uint32_t formulaCount;
    uint32_t rootIndex;      /* 总是 0（bulletml 根） */
    uint32_t flags;          /* bit0: isHorizontal */
    uint32_t childrenTotal;  /* children[] 的元素个数 */
} BmlHeader;

typedef struct {
    uint16_t name;           /* BML_N_* */
    uint16_t type;           /* BML_T_* */
    uint32_t firstChild;
    uint32_t childCount;
    uint16_t refID;
    uint16_t _r0;
    uint32_t formulaRoot;    /* 0xFFFFFFFF = 无公式 */
    uint32_t parent;         /* 0xFFFFFFFF = 无父。运行时可变：
                              * BulletMLRunnerImpl 构造时会把 node_ 列表里的
                              * 节点 parent 清空（原版 setParent(0) 的共享副作用）。 */
} BmlNode;                   /* 24 bytes */

/* 压缩节点记录（16 B）：bml_parse() 在加载期把 BMLB v1 的 24 B BmlNode 原地
 * 压成这个布局（HANDOFF 2026-09-26 (二十一)）。nodeCount ≤ 512、formulaCount
 * ≤ 512、refID ≤ 64，全部 16 位可容纳；哨兵 0xFFFF 取代 0xFFFFFFFF。
 * 遍历是 nodes 表的主要访存（130 个活跃 VM 的表超 4 KB D-cache），24→16 B
 * 让单程序节点表（≤512×16 = 8 KB）逼近可驻留。 */
typedef struct {
    uint8_t  name;          /* BML_N_*（20 种枚举） */
    uint8_t  type;          /* BML_T_*（5 种枚举） */
    uint16_t refID;
    uint16_t firstChild;
    uint16_t childCount;
    uint16_t formulaRoot;   /* 0xFFFF = 无公式 */
    uint16_t parent;        /* 0xFFFF = 无父（运行时可变，同上） */
    uint16_t _pad;
} BmlNodeC;                  /* 16 bytes */

typedef struct {
    int64_t  constVal;       /* Q16.48（与 bml_vm.h 的 fix_t 一致） */
    uint32_t lhs;
    uint32_t rhs;
    uint8_t  op;             /* BML_F_* */
    uint8_t  _p0;
    uint16_t paramId;
} BmlFNode;                  /* 20 bytes */
#pragma pack(pop)

#define BML_NO_FORMULA 0xFFFFFFFFu

/* ---- 扁平公式指令流（2026-09-26 (二十三)）----
 * bml_parse() 折叠之后，把每个公式树按 fx_eval 的递归顺序后序展开成变长
 * 字节流（写在 blob 尾部余量，静态分析：68 程序合计 7,301 B、每程序余量
 * ≥6,464 B），并把 nodes[].formulaRoot 原地改写为流偏移；hdr->flags bit1
 * 置位标记"已扁平"。运行时 fx_run() 用 12 深定栈顺序执行（无递归/无
 * switch-指针追逐）——fx 的 ~700 周期/次解释开销的大头。
 * 语义约束：展开顺序必须与 GCC 对 fx_eval(lhs)+fx_eval(rhs) 的实际求值
 * 顺序一致（RAND 有副作用），由板上 hash 对照验证。
 * RR_NO_FLAT 编掉整个 pass；运行时 g_bml_use_flat（'k' 键）回退 fx_eval。 */
#define FX_END   0x00
#define FX_CONST 0x01   /* + int64 le */
#define FX_PARAM 0x02   /* + uint8 paramId */
#define FX_RAND  0x03
#define FX_ADD   0x04
#define FX_SUB   0x05
#define FX_MUL   0x06
#define FX_DIV   0x07
#define FX_NEG   0x08
#define FX_RANK  0x09   /* runner->get_rank()（BML_F_rank=2，首版遗漏致公式截断） */
#define FX_FLAT_FLAG 0x00000002u   /* hdr->flags bit1 */

#endif /* BML_FORMAT_H */
