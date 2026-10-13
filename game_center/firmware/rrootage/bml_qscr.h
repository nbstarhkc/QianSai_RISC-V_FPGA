/* bml_qscr.h — QSCR: Q16.48 Script Compiled Representation (弹幕协处理器 ISA v1)
 *
 * 设计动机（HANDOFF 2026-09-26 (二十三)(二十四)）：满池单步 11.4ms 里 76% 是
 * CPU 解释弹幕脚本的成本（解释器遍历 31% + 建弹 34% + 公式 11%）。QSCR 把
 * 弹幕脚本加载期一次性编译成顺序指令流：
 *   v1（本轮）：CPU 顺序执行器跑同一指令流（qscr_step），与旧解释器 'q' 键
 *              同启动 A/B；
 *   v2（二期）：同一指令流交给 FPGA 状态机执行（qscript.v），CPU 只发
 *              step/收弹描述 —— 同一 ISA 两种执行后端。
 *
 * 编译语义（v1 覆盖范围，静态分析 68 程序节点分布）：
 *   action   顺序编译子节点                    187 节点
 *   fire     -> Q_FIRE（弹定义内联为独立段）    153
 *   wait     -> Q_WAIT16（term 常量）          105
 *   repeat   -> 常量 times 展开（复制 body）     74
 *   bulletRef-> 内联其 bullet 定义             87
 *   actionRef-> 内联被引体（ref 链 ≤2）          30
 *   vanish   -> Q_VANISH                         30
 *   fireRef  -> 内联其 fire 定义                  3
 *   changeDir/changeSpeed/bullet(独立定义头)  v1 不支持：含这些的 action 整体
 *            回退旧解释器（编译器报不可编译，覆盖统计打印）。
 *
 * 编码（变长 uint8 流）：
 *   0x80 Q_END                       上下文结束（弹消亡）
 *   0x81 Q_WAIT16 u16                挂起 n 逻辑步
 *   0x82 Q_FIRE u16 entry s32 dir s32 spd
 *                                    建弹：新上下文从 entry 跑；dir/spd 为
 *                                    Q16.48 常量（编译期求值；rand/param 公式
 *                                    的 fire 本版不编译）
 *   0x83 Q_VANISH                    请求删除当前弹
 * 上下文（每弹）：{pc u16, wait u16} —— 8B/弹（含对齐），1024 弹 8KB。
 */
#ifndef BML_QSCR_H
#define BML_QSCR_H

#define Q_END    0x80
#define Q_WAIT16 0x81
#define Q_FIRE   0x82
#define Q_VANISH 0x83
/* v1.5：参数来自公式（fpool 索引，执行器调 fx_eval；0xFFFFFFFF = 无公式/0）。
 * wait 步数 = fx_eval(fidx)/FIX_ONE；fire 的 dir/spd 同理。 */
#define Q_WAITF  0x84   /* + u32 fidx */
#define Q_FIREF  0x85   /* + u16 entry + u32 dir_fidx + u32 spd_fidx */
/* v2.1：repeat 公式循环。Q_REPEATF 后紧跟循环体，体尾是 Q_LOOPEND。 */
#define Q_REPEATF 0x86  /* + u32 times_fidx + u16 body_len */
#define Q_LOOPEND 0x87
/* v2.2：changeDir/changeSpeed/accel —— 携带 node 索引，执行时复用 VM 的
 * bml_run_change_* + 每步 bml_changes（ramp 语义 100% 一致）。 */
#define Q_CHANGEDIR 0x88   /* + u16 node */
#define Q_CHANGESPD 0x89   /* + u16 node */
#define Q_ACCEL     0x8A   /* + u16 node */
/* v2.3：fire 全型（aim/relative/sequence）—— 携带 fire 节点索引，执行时
 * 复用 bml_run_fire 求值 dir/spd 到 cold，再建弹。 */
#define Q_FIREV     0x8B   /* + u16 fire_node + u16 entry */

#define QSCR_MAX_PROGRAMS 160
#define QSCR_MAX_CONTEXTS 1024

#define QSCR_LOOP_MAX 2   /* 静态分析：repeat 嵌套最大 2 层 */

struct BmlImpl;   /* 前向声明（真 VM 状态由执行器侧分配，见 QscrCtxExt） */
struct BmlCold;

typedef struct {
    uint16_t pc;          /* 流内偏移 */
    uint16_t wait;        /* 剩余等待步数 */
    uint16_t prog;        /* 所属程序（BATTERY Q_END 重启用） */
    uint8_t  loop_top;    /* 循环栈深度 */
    uint8_t  _pad;
    int      actTurn;     /* v3.0：VM 语义的逻辑时间轴（-1 = 未初始化） */
    struct { uint16_t cnt; uint16_t pc; uint16_t end; } loop[QSCR_LOOP_MAX];
    /* v2.2：changeDir/changeSpeed/accel 的 ramp 状态与每步应用。
     * 由 bml_vm.c 的 QscrCtxExt 指向真 BmlImpl/BmlCold（DDR 分配）。 */
    struct BmlImpl* vm;
    struct BmlCold* cold;
} QscrCtx;

#endif /* BML_QSCR_H */
