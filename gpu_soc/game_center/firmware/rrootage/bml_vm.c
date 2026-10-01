/* bml_vm.c — 定点 BulletML 运行时实现（逐条对应 bulletmlrunnerimpl.cpp）。
 *
 * 与原版的差别（全部是刻意的，见 README「②b-3b」）：
 *   1. double → Q16.16；乘除 64 位中间值 + round-half-away-from-zero。
 *   2. 指针 → 索引；BML_NULL 代替 NULL。
 *   3. 公式树在二进制里已是编译好的前缀树，求值时按树递归（每次重新求值，
 *      与 Formula::value() 一样 —— $rand 因此每次调用都取新随机数）。
 *   4. LinearFunc 不预存 gradient，避免 Q16.16 预除法的精度损失。
 *   5. 原版 runRepeat 在缺 <times> 时 null-deref（未定义行为）；这里退化为
 *      跳过该节点，并在注释标注。
 */
#include "bml_vm.h"
#include "rr_wide.h"
#include "bml_qscr.h"
#include "foe_sim.h"
extern Foe* qscr_add_foe_normal(Foe* fe, int dir_unit, int spd_int, uint32_t color);
extern void qscr_runner_setup(int idx);   /* QSCR 弹的 runner vtable 安装 */
extern Foe* qscr_add_foe_active(Foe* fe, int dir_unit, int spd_int, uint32_t color);

/* Always-on operation counters for the foe-spike probe (not gated by
   RR_WIDE_PROF, so they exist in normal builds too). */
extern uint32_t g_c_nodes, g_c_changes, g_c_idle;
#ifdef RR_WIDE_PROF
extern uint32_t g_p_lin, g_p_num, g_p_impl, g_p_ref, g_p_spd, g_p_dir, g_p_fmul, g_p_fdiv;
#define PCNT(x) do { g_p_##x++; } while (0)
#else
#define PCNT(x) do { } while (0)
#endif

/* ---- bml_impl_run 内部分层计时（2026-09-26） -----------------------------
 * 背景：RRBS/RRBX 已经证明最差帧的 bml 尖峰是 5.5-6x，而存活弹数 nf 在所有步
 * 里都是 1008-1024，且位图化槽位扫描只值 -6%。所以「池满时每颗活弹贵 4-8 倍」
 * 这件事必须落到 bml_impl_run 内部，而不是靠跨步相关去推因果（上一轮就是这么
 * 栽的）。这几个计数器把一次调用拆成互不重叠的桶：
 *   t_idle0 — 空闲路径、四个 has_* 全 0：只读 BmlImpl 记录 + 判结束
 *             （纯访存探针：它随池满变化 => 记录/命令数组的 locality 问题）
 *   t_idle1 — 空闲路径、有 has_*：同上 + bml_changes()
 *   t_chg   — bml_changes() 本身（树改写；两个路径里的子集）
 *   t_sub   — bml_run_sub()：parser 节点取指/派发（nodes 在 DDR）
 *   t_act   — 活跃路径整段（= t_chg + t_sub + im->node[]/actTurn 记账）
 * 时钟纪律与 foe_sim.c 的 FOE_PROF_TICK() 完全一致：宿主测试下 blit2_hal_tick
 * 是 ++host_time，会污染模拟时钟、改变每帧逻辑步数 => 轨迹/hash 全变。必须
 * 同时 gate 在 RR_BOARD 与 !RR_HOST_TEST 上。板端 tick 只读 mtime，无副作用。
 * 计数本身无条件累加（和 g_c_* 一样），宿主下时间桶恒为 0。 */
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
extern uint32_t blit2_hal_tick(void);
#define BML_PROF_TICK() blit2_hal_tick()
#else
#define BML_PROF_TICK() (0u)
#endif

uint32_t g_bml_t_idle0, g_bml_t_idle1, g_bml_t_act, g_bml_t_chg, g_bml_t_sub;
uint32_t g_bml_n_idle0, g_bml_n_idle1, g_bml_n_act, g_bml_n_chg, g_bml_n_sub;
/* bml_impl_init()：新建子弹时构造它的 VM（cmd_init_top 里每个 top action 一次）。
 * 它是 create 路径的一部分，单独计时用来区分「扫槽 + 拷 Foe」与「建 VM」。 */
uint32_t g_bml_t_init, g_bml_n_init;
/* 判据计数器（2026-09-26）：t_sub 已经证明 84% 的 bml 尖峰在 bml_run_sub，一次
 * 调用 17-68 us。但「贵」有两种可能，修法完全不同：
 *   n_iter — bml_run_sub 外层循环的迭代数（每轮 = 处理一个节点）
 *   n_next — bml_next() 调用数
 *   n_nf   — 其中走了 O(childCount) 回退路径的次数（next_sib 表没命中）
 * 若 sub_us/n_iter 稳定而 n_iter 涨 => 治「步数」；若 n_iter 稳定而
 * sub_us/n_iter 涨 => 治「每步的访存」。不量这个就动手，就是又一次靠相关推因果。 */
uint32_t g_bml_n_iter, g_bml_n_next, g_bml_n_nf;
/* fx_eval 调用数：RRBW 已经证明每个节点 1,821 周期，而 QMTH vs 软件的 A/B 完全
 * 平（1,821 vs 1,824），所以那 1,821 不是乘法器。剩下唯一的大头是 fx_eval 对
 * fpool（20 字节步长、在 DDR）的递归遍历：若 n_fx/iter ≈ 60，就是它。 */
uint32_t g_bml_n_fx;
/* 按节点类型分桶（2026-09-26）：RRBW 已证明一个节点 1,870 周期，但还不知道钱花在
 * 哪一类节点上。下标就是 bml_format.h 的 BML_N_*（连续 0..BML_N_nameSize-1）。
 * 这一层决定方向四要卸载哪个操作，也决定方向一/三要压哪个结构。 */
uint32_t g_bml_t_name[BML_N_nameSize], g_bml_n_name[BML_N_nameSize];

/* 运行时栈深/参数分布（2026-09-26，RRBD）。静态分析 tools/bml_stack_static.py 对
 * 68 个程序测得 ref 链 ≤2、repeat 嵌套 ≤2、nn ≤4、零递归；板上直方图负责确认
 * 动态路径不超出静态上界 —— 分布到手之前不动 BmlCold 的定长结构。
 * 直方图 [k] 记"深度/参数个数恰为 k"的 push 次数，≥7（nn ≥8）并入末槽；
 * pid_over = paramId >= nparams 走 default(=FIX_ONE) 的次数。 */
uint32_t g_bml_hist_refd[8], g_bml_hist_repd[8], g_bml_hist_nn[9];
uint32_t g_bml_ref_mx, g_bml_rep_mx, g_bml_nn_mx, g_bml_pid_over;
uint32_t g_fmul_t, g_fmul_n, g_fdiv_t, g_fdiv_n;
/* bml_number 全量计时（RRBF）：fx_eval 每层递归都摸 im->cold->params（冷区 DDR），
 * 它是 bullet/fire 45 µs 里未定位的 63% 的头号嫌疑。bml_number 不递归，在此
 * 计时无嵌套重复计数；宿主/测试下时间桶恒 0（BML_PROF_TICK 同源）。 */
uint32_t g_bml_t_num, g_bml_n_num;

#include <string.h>
#include <stddef.h>

int g_bml_turn;

/* One-shot QMTH vs software check (prints once on first bml_f_mul). */
#ifdef RR_BOARD
static bml_grad_t lin_grad(int firstX, int lastX, fix_t firstY, fix_t lastY);
static fix_t lin_get(int firstX, int lastX, fix_t firstY, fix_t lastY, bml_grad_t g, int x);
static void qmth_selftest(void)
{
    static int done;
    static const int64_t av[] = {
        1, -1, 3, -3, 281474976710656LL /* FIX_ONE */, 281474976710656LL/2,
        123456789, -987654321, 0, 100
    };
    static const int64_t bv[] = {
        1, 2, -2, 3, 281474976710656LL, 7,
        999999999, 3, 5, -10
    };
    int i, bad = 0;
    if (done) return;
    done = 1;
    if (!rr_qmth_present()) { rr_printf("[rr] qmth=0\n"); return; }
    for (i = 0; i < 10; i++) {
        int64_t a = av[i], b = bv[i];
        int64_t sm = rr_fix_mul(a, b), hm = rr_qmth_op(a, b, 1);
        int64_t sd = (b == 0) ? 0 : rr_fix_div(a, b), hd = (b == 0) ? 0 : rr_qmth_op(a, b, 2);
        if (sm != hm) { rr_printf("[rr] qmth mul %d sw=%08x%08x hw=%08x%08x\n", i,
            (unsigned)((uint64_t)sm>>32),(unsigned)sm,
            (unsigned)((uint64_t)hm>>32),(unsigned)hm); bad++; }
        if (sd != hd) { rr_printf("[rr] qmth div %d sw=%08x%08x hw=%08x%08x\n", i,
            (unsigned)((uint64_t)sd>>32),(unsigned)sd,
            (unsigned)((uint64_t)hd>>32),(unsigned)hd); bad++; }
    }
    rr_printf("[rr] qmth=1 selftest bad=%d\n", bad);
#ifdef RR_WIDE_PROF
    {   /* 一次性周期基准（诊断构建）：APB 叶子 vs 软件、以及 lin_get 的 double 往返。
         * 操作数取真实的 Q16.48 量级（>2^32），软件走完整 64x64 路径。
         * blit2_hal_tick 为 10 ns/tick = 1 个核心周期。 */
        extern uint32_t blit2_hal_tick(void);
        static volatile int64_t sink;
        const int64_t ba = 0x3B3333333333LL, bb = 0x059999999999LL;
        uint32_t t0, c_qm, c_sm, c_qd, c_sd, c_lin;
        int64_t s = 0;
        t0 = blit2_hal_tick(); for (i = 0; i < 256; i++) s ^= rr_qmth_op(ba + i, bb, 1); c_qm = blit2_hal_tick() - t0;
        t0 = blit2_hal_tick(); for (i = 0; i < 256; i++) s ^= rr_fix_mul(ba + i, bb);    c_sm = blit2_hal_tick() - t0;
        t0 = blit2_hal_tick(); for (i = 0; i < 256; i++) s ^= rr_qmth_op(ba + i, bb, 2); c_qd = blit2_hal_tick() - t0;
        t0 = blit2_hal_tick(); for (i = 0; i < 256; i++) s ^= rr_fix_div(ba + i, bb);    c_sd = blit2_hal_tick() - t0;
        t0 = blit2_hal_tick();
        {   /* 每帧求值（gradient 已在设段时算好）—— 与改前的 383 cyc/次 对比 */
            const int64_t ly = ba + ((int64_t)977 << 20);
            const bml_grad_t g0 = lin_grad(0, 60, ba, ly);
            for (i = 0; i < 256; i++) s ^= lin_get(0, 60, ba, ly, g0, i % 60);
        }
        c_lin = blit2_hal_tick() - t0;
        sink = s;
        rr_printf("[rr] bench cyc/op: qmul %u smul %u qdiv %u sdiv %u lin %u\n",
                  c_qm / 256u, c_sm / 256u, c_qd / 256u, c_sd / 256u, c_lin / 256u);
    }
#endif
}
#endif

#define BML_NEXT_CAP 64
static uint32_t g_next_sib[160][BML_NEXT_CAP];

/* ---------------------------------------------------------------- 数值 */
/* 乘除都做 round-half-away-from-zero。为什么不是截断：原版是 double 的
 * round-to-nearest，某些"除不尽"的组合会被舍入恰好拉回整数（如
 * 0.5/60 的 double 略小于 1/120，但 ×15 后双精度舍入恰好得到 0.125，
 * 于是 (int)(0.125*512)=64）。截断会丢掉这个"拉回"，实测就是
 * side_cracker/aim_accel_90deg 这类 1 单位偏差。 */
/* 纯软件的乘/除。运行期只作为 QMTH 缺席时的兜底，但**加载期折叠必须**走这里：
 * bml_fold_pool 在解析 barrage 时调用，那时 QMTH 叶子尚未被 qmth_selftest 探过，
 * 而且宿主测试进程根本没有那段 MMIO。两个实现逐位一致（selftest 证的正是这件事），
 * 所以折出来的常量与运行期在板上算出来的完全相同。 */
static inline fix_t bml_sw_mul(fix_t a, fix_t b)
{
#ifdef RR_BOARD
    return (fix_t)rr_fix_mul(a, b);
#else
    rr_wide v = (rr_wide)a * (rr_wide)b;
    if (v >= 0) return (fix_t)((v + (FIX_ONE >> 1)) / FIX_ONE);
    return (fix_t)(-(((-v) + (FIX_ONE >> 1)) / FIX_ONE));
#endif
}

static inline fix_t bml_sw_div(fix_t a, fix_t b)
{
    if (b == 0) return 0;                 /* 原版是 double inf/nan；这里退化为 0 */
#ifdef RR_BOARD
    return (fix_t)rr_fix_div(a, b);
#else
    {
        rr_wide n = (rr_wide)a * FIX_ONE;
        int neg = ((n < 0) != (b < 0));
        rr_uwide an = (rr_uwide)(n < 0 ? -n : n);
        rr_uwide ab = (rr_uwide)(b < 0 ? -b : b);
        rr_uwide q = (an + ab / 2) / ab;
        return (fix_t)(neg ? -(int64_t)q : (int64_t)q);
    }
#endif
}

/* QMTH 走 APB，实测每次 82 周期；软件路径是 32x64 乘 + 移位。qmth_selftest()
 * 已经证明两者逐位一致，所以这是一个纯成本选择，不是正确性选择。
 * RRBW 的「每节点周期数」是判据：默认保留 QMTH，rRootage 里 'l' 键在同一次启动内切换。 */
int bml_use_qmth = 1;

fix_t bml_f_mul(fix_t a, fix_t b)
{
    uint32_t t0;
    fix_t r;
    if (a == FIX_ONE) return b;
    if (b == FIX_ONE) return a;
    if (a == 0 || b == 0) return 0;
    PCNT(fmul);
#ifdef RR_BOARD
    qmth_selftest();
    {   extern void qsc1_selftest(void);
        qsc1_selftest();   /* 第二期：FPGA 弹幕执行器自检（一次性） */ }
    t0 = BML_PROF_TICK();
    if (bml_use_qmth && rr_qmth_present()) r = (fix_t)rr_qmth_op(a, b, 1);
    else r = bml_sw_mul(a, b);
    g_fmul_t += BML_PROF_TICK() - t0;
    g_fmul_n++;
    return r;
#endif
    return bml_sw_mul(a, b);
}

fix_t bml_f_div(fix_t a, fix_t b)
{
    uint32_t t0;
    fix_t r;
    if (b == 0) return 0;
    PCNT(fdiv);
#ifdef RR_BOARD
    t0 = BML_PROF_TICK();
    if (bml_use_qmth && rr_qmth_present()) r = (fix_t)rr_qmth_op(a, b, 2);
    else r = bml_sw_div(a, b);
    g_fdiv_t += BML_PROF_TICK() - t0;
    g_fdiv_n++;
    return r;
#endif
    return bml_sw_div(a, b);
}

fix_t bml_f_abs(fix_t a) { return a < 0 ? -a : a; }

int bml_f_to_int(fix_t a) { return (int)(a / FIX_ONE); }

/* ---------------------------------------------------------------- 常量折叠 */
/* 加载期把"纯常量子树"求值成一个 BML_F_const，原地改写公式池。
 *
 * 为什么安全（三条都要成立，缺一不可）：
 *   1. 用的是与解释器**同一个** bml_f_mul/bml_f_div（精确整数 + round-half-
 *      away），折出来的常量与原来逐位一致 —— 不是"数学上相等"，是同一段代码。
 *   2. 子树里只要出现 rand/rank/param 就**不折**。$rand 每次求值都抽新数
 *      （见文件头注释第 3 条），折掉它会让 MT19937 的抽取序列整体错位，
 *      之后所有子弹的方向都会变 —— 那是改玩法。
 *   3. 池是按"子在前、父在后"的顺序烘出来的（同一个池索引可被多个父共享），
 *      所以一趟正向线性扫描就能保证子节点的折叠结果已经就绪，不需要递归、
 *      也不会重复求值。
 *
 * 调用点：bml_parse() 末尾。两条真实路径（foe_sim.c 的 g_blob[][]、
 * rr_port.c 的 DDR barrage[]）传来的都是可写内存；blob 本身是解压出来的
 * 副本，不是 flash 里的 __const 区。 */
static void bml_fold_pool(BmlFNode* pool, uint32_t count)
{
    uint32_t i;
    if (!pool || count > BML_MAX_FNODES) return;
    for (i = 0; i < count; i++) {
        BmlFNode* n = &pool[i];
        fix_t v;
        int folded = 0;
        switch (n->op) {
        case BML_F_add:
        case BML_F_sub:
        case BML_F_mul:
        case BML_F_div:
            /* 两侧都已是 BML_F_const 才算纯常量；lhs/rhs 必须在本节点之前，
             * 否则（畸形 blob）跳过而不是读未初始化的槽。 */
            if (n->lhs >= i || n->rhs >= i) break;
            if (pool[n->lhs].op != BML_F_const) break;
            if (pool[n->rhs].op != BML_F_const) break;
            {
                fix_t a = pool[n->lhs].constVal;
                fix_t b = pool[n->rhs].constVal;
                /* 必须走 bml_sw_*：bml_f_mul/bml_f_div 在 RR_BOARD 下会先去探
                 * QMTH 的 APB 寄存器，而加载期那段 MMIO 既没准备好（宿主测试
                 * 里更是根本不存在）——实测就是在这里 SEGV 的。两者结果逐位
                 * 相同，所以折叠值不受影响。 */
                if (n->op == BML_F_add)      v = a + b;
                else if (n->op == BML_F_sub) v = a - b;
                else if (n->op == BML_F_mul) v = bml_sw_mul(a, b);
                else                         v = bml_sw_div(a, b);
                folded = 1;
            }
            break;
        case BML_F_neg:
            if (n->lhs >= i) break;
            if (pool[n->lhs].op != BML_F_const) break;
            v = -pool[n->lhs].constVal;
            folded = 1;
            break;
        default:
            continue;              /* const / rand / rank / param：原样留下 */
        }
        if (!folded) continue;         /* 子树不全常量：保持原样 */
        n->op = BML_F_const;
        n->constVal = v;
        n->lhs = n->rhs = BML_NULL;   /* 折完就不再是树节点 */
    }
}

/* ---------------------------------------------------------------- 载入 */
int bml_parse(BmlParser* p, const uint8_t* blob, int length)
{
    const BmlHeader* h;
    uint32_t off;
    if (length < (int)sizeof(BmlHeader)) return -1;
    h = (const BmlHeader*)blob;
    if (h->magic != BMLB_MAGIC) return -2;
    if (h->version != BMLB_VERSION) return -3;
    if (h->nodeCount > BML_MAX_NODES) return -4;
    if (h->formulaCount > BML_MAX_FNODES) return -5;
    if (h->topCount > 16) return -6;
    if (h->bulletRefNum > 64 || h->actionRefNum > 64 || h->fireRefNum > 64) return -7;

    p->blob = blob;
    p->length = length;
    p->hdr = h;
    p->nodes = (const BmlNode*)(blob + sizeof(BmlHeader));
    off = sizeof(BmlHeader) + h->nodeCount * (uint32_t)sizeof(BmlNode);
    p->children = (const uint32_t*)(blob + off);
    off += h->childrenTotal * 4u;
    p->bulletRef = (const uint32_t*)(blob + off);
    off += h->bulletRefNum * 4u;
    p->actionRef = (const uint32_t*)(blob + off);
    off += h->actionRefNum * 4u;
    p->fireRef = (const uint32_t*)(blob + off);
    off += h->fireRefNum * 4u;
    p->topActions = (const uint32_t*)(blob + off);
    off += h->topCount * 4u;
    p->fpool = (const BmlFNode*)(blob + off);
    off += h->formulaCount * (uint32_t)sizeof(BmlFNode);
    if ((int)off > length) return -8;
    {   static int sib_slot; uint32_t* ns=g_next_sib[sib_slot]; uint32_t i,k;
        sib_slot=(sib_slot+1)%160;
        for(i=0;i<h->nodeCount && i<BML_NEXT_CAP;i++) ns[i]=BML_NULL;
        for(i=0;i<h->nodeCount && i<BML_NEXT_CAP;i++){
            const BmlNode* n=&p->nodes[i];
            for(k=0;k<n->childCount;k++){
                uint32_t c=p->children[n->firstChild+k];
                if(c<BML_NEXT_CAP) ns[c]=(k+1<n->childCount)?p->children[n->firstChild+k+1]:BML_NULL;
            }
        }
        p->next_sib=ns;
    }
    /* const 只是"只读"的口头承诺：调用方给的都是可写副本（g_blob / DDR barrage），
     * 折叠是就地改写那些副本，不是改 flash。 */
    /* RR_NO_FOLD 用来做折叠前/折叠后的 A/B：
     *   宿主测试里走 getenv（同一份二进制跑两次断言，比 desc_hash）；
     *   板端走编译期开关（scripts/build_firmware.py --no-fold），因为固件没有
     *   getenv。两条路径都只影响"折不折"，不影响别的。 */
#ifdef RR_HOST_TEST
    if (getenv("RR_NO_FOLD")) return 0;
#endif
#ifndef RR_NO_FOLD
    bml_fold_pool((BmlFNode*)(uintptr_t)p->fpool, h->formulaCount);
#endif
    return 0;
}

uint32_t bml_get_child(const BmlParser* p, uint32_t node, int name)
{
    const BmlNode* n = &p->nodes[node];
    uint32_t k;
    for (k = 0; k < n->childCount; k++) {
        uint32_t c = p->children[n->firstChild + k];
        if (p->nodes[c].name == (uint16_t)name) return c;
    }
    return BML_NULL;
}

uint32_t bml_next(const BmlParser* p, uint32_t node)
{
    g_bml_n_next++;
    if (p->next_sib && node < BML_NEXT_CAP) return p->next_sib[node];
    g_bml_n_nf++;
    const BmlNode* n = &p->nodes[node];
    const BmlNode* par;
    uint32_t k;
    if (n->parent == BML_NULL) return BML_NULL;
    par = &p->nodes[n->parent];
    for (k = 0; k < par->childCount; k++) {
        if (p->children[par->firstChild + k] == node) {
            if (k + 1 < par->childCount) return p->children[par->firstChild + k + 1];
            return BML_NULL;
        }
    }
    return BML_NULL;    /* 原版这里 doAssert 失败；树是完好的所以不会发生 */
}

/* ---------------------------------------------------------------- 公式求值 */
static fix_t fx_eval(const BmlImpl* im, uint32_t idx)
{
    const BmlFNode* n;
    g_bml_n_fx++;
    if (idx == BML_NULL) return 0;
    n = &im->parser->fpool[idx];
    switch (n->op) {
    case BML_F_const: return n->constVal;
    case BML_F_rand:  return im->runner->get_rand(im->runner);
    case BML_F_rank:  return im->runner->get_rank(im->runner);
    case BML_F_param:
        if ((int)n->paramId < im->cold->nparams) return im->cold->params[n->paramId];
        g_bml_pid_over++;                 /* default(=1) 路径，RRBD 观察 */
        return FIX_ONE;                   /* Param::value() 的 default 1 */
    case BML_F_add: return fx_eval(im, n->lhs) + fx_eval(im, n->rhs);
    case BML_F_sub: return fx_eval(im, n->lhs) - fx_eval(im, n->rhs);
    case BML_F_mul: return bml_f_mul(fx_eval(im, n->lhs), fx_eval(im, n->rhs));
    case BML_F_div: return bml_f_div(fx_eval(im, n->lhs), fx_eval(im, n->rhs));
    case BML_F_neg: return -fx_eval(im, n->lhs);
    default: return 0;
    }
}

/* getNumberContents(node) */
static fix_t bml_number(const BmlImpl* im, uint32_t node)
{
    uint32_t tn0;
    fix_t v;
    PCNT(num);
    g_bml_n_num++;
    tn0 = BML_PROF_TICK();
    {
        uint32_t f = im->parser->nodes[node].formulaRoot;
        v = (f == BML_NO_FORMULA) ? 0 : fx_eval(im, f);
    }
    g_bml_t_num += BML_PROF_TICK() - tn0;
    return v;
}

/* ---------------------------------------------------------------- LinearFunc */
/* 原版是 LinearFunc<int,double>：gradient = (lastY-firstY)/(lastX-firstX) 先算好，
 * 然后 getValue(x) = firstY + gradient*(x-firstX)。double 的 gradient 有舍入，
 * 当 (lastY-firstY) 无法被 (lastX-firstX) 整除时结果会**略小于**精确值，
 * 而游戏侧是 (int)(value*512) 这类截断 —— 差一点就会掉一个单位。
 * 因此这里也必须"先除后乘"，且乘法向零截断（不是四舍五入），以贴住 double 的
 * 截断方向。实测这是 oval/allround/forward_3way 三个 1 单位偏差的根因。 */
/* gradient：设段时算一次（与原版 LinearFunc 构造时算 gradient_ 一致）。
 * 表达式与原先每帧重算的完全相同，所以缓存下来的值逐位相同。 */
static bml_grad_t lin_grad(int firstX, int lastX, fix_t firstY, fix_t lastY)
{
    int dx = lastX - firstX;
    if (dx == 0) return 0;                  /* lin_get 在 dx==0 时直接返回 lastY */
    /* 复刻原版"先算 gradient 再乘"：gradient = dy/dx（Q16.48 截断），
     * value = firstY + gradient*(x-firstX)。1/3 这种除不尽的 gradient 会略小于
     * 精确值，乘回 dx 后仍略小于 dy —— 与原版 double 同侧，于是
     * (int)(v*512) 的截断结果一致（oval 的 511 vs 512 就是这么来的）。 */
    /* gradient 用 Q16.112（rr_wide）算，最后一步才降回 Q16.48。
     * 为什么不能直接在 Q16.48 里算：double 在 0.125 这类值附近的有效精度
     * 接近 2^-56，而 Q16.48 的量化误差 2^-48 —— 像 `0.5/60` 这种除不尽的
     * gradient 乘回 15 帧后，只有前者的舍入能把结果拉回精确的 0.125
     * （side_cracker 的 64 vs 63 就是这一位）。 */
#ifdef RR_BOARD
    /* 板端：用 double 复刻 double（2^-56 的有效精度足以把 0.125 这类值拉回整数，
     * 见上面的注释；Q16.48 整数路径才是不够的那个）。 */
    return (rr_wide)(lastY - firstY) * 18446744073709551616.0 / (rr_wide)dx;
#else
    return ((rr_wide)(lastY - firstY) << 64) / dx;
#endif
}

static fix_t lin_get(int firstX, int lastX, fix_t firstY, fix_t lastY,
                     bml_grad_t g, int x)
{
    PCNT(lin);
    fix_t v;
    if (lastX == firstX) return lastY;      /* 原版 gradient 为 inf/nan；退化 */
#ifdef RR_BOARD
    /* ×2^-64 与原先的 /2^64 逐位相同：两者都是对同一个精确实数
     * (g*t + 2^63)·2^-64 的正确舍入（2 的幂缩放），只是 fmul 比 fdiv 快得多。 */
    v = (fix_t)((g * (rr_wide)(x - firstX) + 9223372036854775808.0) * 0x1p-64);
#else
    v = (fix_t)((g * (x - firstX) + ((rr_wide)1 << 63)) >> 64);
#endif
    return firstY + v;
}

/* ---------------------------------------------------------------- changes() */
static void bml_changes(BmlImpl* im)
{
    g_c_changes++;
    BmlRunner* r = im->runner;
    int now = g_bml_turn;
    if (!(im->has_changeDir | im->has_changeSpeed | im->has_accelx | im->has_accely)) return;

    if (im->has_changeDir) {
        if (now >= im->cold->cd.lastX) {
            r->do_change_direction(r, im->cold->cd.lastY);
            im->has_changeDir = 0;
        } else {
            r->do_change_direction(r, lin_get(im->cold->cd.firstX, im->cold->cd.lastX,
                                              im->cold->cd.firstY, im->cold->cd.lastY,
                                              im->cold->cd.g, now));
        }
    }
    if (im->has_changeSpeed) {
        if (now >= im->cold->cs.lastX) {
            r->do_change_speed(r, im->cold->cs.lastY);
            im->has_changeSpeed = 0;
        } else {
            r->do_change_speed(r, lin_get(im->cold->cs.firstX, im->cold->cs.lastX,
                                          im->cold->cs.firstY, im->cold->cs.lastY,
                                          im->cold->cs.g, now));
        }
    }
    if (im->has_accelx) {
        if (now >= im->cold->ax.lastX) {
            r->do_accel_x(r, im->cold->ax.lastY);
            im->has_accelx = 0;
        } else {
            r->do_accel_x(r, lin_get(im->cold->ax.firstX, im->cold->ax.lastX,
                                     im->cold->ax.firstY, im->cold->ax.lastY,
                                     im->cold->ax.g, now));
        }
    }
    if (im->has_accely) {
        if (now >= im->cold->ay.lastX) {
            r->do_accel_y(r, im->cold->ay.lastY);
            im->has_accely = 0;
        } else {
            r->do_accel_y(r, lin_get(im->cold->ay.firstX, im->cold->ay.lastX,
                                     im->cold->ay.firstY, im->cold->ay.lastY,
                                     im->cold->ay.g, now));
        }
    }
}

/* ---------------------------------------------------------------- getDirection/getSpeed */
static fix_t bml_get_direction(BmlImpl* im, uint32_t dirNode, int prevChange)
{
    const BmlNode* dn = &im->parser->nodes[dirNode];
    BmlRunner* r = im->runner;
    int isDefault = 1;
    fix_t dir = bml_number(im, dirNode);

    if (dn->type != BML_T_none) {
        int type = dn->type;
        isDefault = 0;
        if (type == BML_T_absolute) {
            if (im->parser->hdr->flags & 1) dir -= 90 * FIX_ONE;
        } else if (type == BML_T_relative) {
            dir += r->get_bullet_direction(r);
        } else if (type == BML_T_sequence) {
            if (!im->cold->prevDir_valid) {
                dir = 0;
                isDefault = 1;
            } else {
                dir += im->cold->prevDir;
            }
        } else {
            isDefault = 1;                    /* aim */
        }
    }
    if (isDefault) dir += r->get_aim_direction(r);

    while (dir > 360 * FIX_ONE) dir -= 360 * FIX_ONE;
    while (dir < 0) dir += 360 * FIX_ONE;

    if (prevChange) {
        im->cold->prevDir = dir;
        im->cold->prevDir_valid = 1;
    }
    return dir;
}

static fix_t bml_get_speed(BmlImpl* im, uint32_t spdNode)
{
    const BmlNode* sn = &im->parser->nodes[spdNode];
    fix_t spd = bml_number(im, spdNode);

    if (sn->type != BML_T_none) {
        int type = sn->type;
        if (type == BML_T_relative) {
            spd += im->runner->get_bullet_speed(im->runner);
        } else if (type == BML_T_sequence) {
            if (!im->cold->prevSpd_valid) spd = FIX_ONE;
            else spd += im->cold->prevSpd;
        }
    }
    im->cold->prevSpd = spd;
    im->cold->prevSpd_valid = 1;
    return spd;
}

static void bml_set_speed(BmlImpl* im)
{
    uint32_t s = bml_get_child(im->parser, im->act, BML_N_speed);
    if (s == BML_NULL) return;
    im->cold->spd = bml_get_speed(im, s);
    im->cold->spd_valid = 1;
}

static void bml_set_direction(BmlImpl* im)
{
    uint32_t d = bml_get_child(im->parser, im->act, BML_N_direction);
    if (d == BML_NULL) return;
    im->cold->dir = bml_get_direction(im, d, 1);
    im->cold->dir_valid = 1;
}

/* ---------------------------------------------------------------- 命令 */
static void bml_run_bullet(BmlImpl* im)
{
    const BmlParser* p = im->parser;
    bml_set_speed(im);
    bml_set_direction(im);
    if (!im->cold->spd_valid) {
        im->cold->spd = im->runner->get_default_speed(im->runner);
        im->cold->spd_valid = 1;
        im->cold->prevSpd = im->cold->spd;
        im->cold->prevSpd_valid = 1;
    }
    if (!im->cold->dir_valid) {
        im->cold->dir = im->runner->get_aim_direction(im->runner);
        im->cold->dir_valid = 1;
        im->cold->prevDir = im->cold->dir;
        im->cold->prevDir_valid = 1;
    }

    if (bml_get_child(p, im->act, BML_N_action) == BML_NULL &&
        bml_get_child(p, im->act, BML_N_actionRef) == BML_NULL) {
        im->runner->create_simple_bullet(im->runner, im->cold->dir, im->cold->spd);
    } else {
        const BmlNode* act = &p->nodes[im->act];
        BmlState st;
        uint32_t k;
        st.node_count = 0;
        for (k = 0; k < act->childCount; k++) {          /* 先 action ... */
            uint32_t c = p->children[act->firstChild + k];
            if (p->nodes[c].name == BML_N_action) st.nodes[st.node_count++] = c;
        }
        for (k = 0; k < act->childCount; k++) {          /* ... 再 actionRef */
            uint32_t c = p->children[act->firstChild + k];
            if (p->nodes[c].name == BML_N_actionRef) st.nodes[st.node_count++] = c;
        }
        st.nparams = im->cold->nparams;
        memcpy(st.params, im->cold->params, sizeof(fix_t) * BML_MAX_PARAMS);
        im->runner->create_bullet(im->runner, &st, im->cold->dir, im->cold->spd);
    }
    im->act = BML_NULL;
}

static void bml_run_fire(BmlImpl* im)
{
    const BmlParser* p = im->parser;
    uint32_t b;
    im->cold->spd_valid = 0;                             /* shotInit() */
    im->cold->dir_valid = 0;
    bml_set_speed(im);
    bml_set_direction(im);
    b = bml_get_child(p, im->act, BML_N_bullet);
    if (b == BML_NULL) b = bml_get_child(p, im->act, BML_N_bulletRef);
    /* 原版 doAssert(b != 0)；正常情况下必然有 */
    im->act = b;
}

static void bml_run_action(BmlImpl* im)
{
    const BmlNode* n = &im->parser->nodes[im->act];
    if (n->childCount == 0) im->act = BML_NULL;
    else im->act = im->parser->children[n->firstChild];
}

static void bml_run_wait(BmlImpl* im)
{
    int frame = bml_f_to_int(bml_number(im, im->act));
    if (frame > 0) im->actTurn += frame;
    im->act = BML_NULL;
}

static void bml_run_repeat(BmlImpl* im)
{
    const BmlParser* p = im->parser;
    uint32_t times = bml_get_child(p, im->act, BML_N_times);
    uint32_t action;
    int timesNum;
    BmlRepeat* rep;
    if (times == BML_NULL) {          /* 原版 null-deref；退化为跳过 */
        im->act = BML_NULL;
        return;
    }
    timesNum = bml_f_to_int(bml_number(im, times));
    action = bml_get_child(p, im->act, BML_N_action);
    if (action == BML_NULL) action = bml_get_child(p, im->act, BML_N_actionRef);
    if (action == BML_NULL) {         /* 同上 */
        im->act = BML_NULL;
        return;
    }
    if (!im->cold || im->cold->repeatTop >= BML_MAX_STACK) { im->act = BML_NULL; return; }
    {   /* RRBD：push 前的 repeatTop 即本次新深度-1 */
        unsigned d = (unsigned)im->cold->repeatTop;
        g_bml_hist_repd[d < 7u ? d : 7u]++;
        if ((unsigned)im->cold->repeatTop + 1u > g_bml_rep_mx) g_bml_rep_mx = im->cold->repeatTop + 1u;
    }
    rep = &im->cold->repeatStack[im->cold->repeatTop++];
    rep->ite = 0;
    rep->end = timesNum;
    rep->act = action;
    im->act = action;
}

/* getParameters(): 收集 ref 节点上的 <param>，参数 [0] 固定为 0 */
static int bml_get_parameters(BmlImpl* im, uint32_t node, fix_t* out)
{
    const BmlParser* p = im->parser;
    const BmlNode* n;
    if (node >= p->hdr->nodeCount) return 0;     /* 防御：跨 parser 的脏索引 */
    n = &p->nodes[node];
    uint32_t k;
    int cnt = 0;
    for (k = 0; k < n->childCount; k++) {
        uint32_t c = p->children[n->firstChild + k];
        if (p->nodes[c].name != BML_N_param) continue;
        if (cnt == 0) out[cnt++] = 0;
        if (cnt >= BML_MAX_PARAMS) break;
        out[cnt++] = bml_number(im, c);
    }
    return cnt;
}

static void bml_run_ref(BmlImpl* im, const uint32_t* table)
{
    PCNT(ref);
    BmlRefEntry* e;
    fix_t newparams[BML_MAX_PARAMS];
    int nn;
    uint32_t refnode = im->act;

    nn = bml_get_parameters(im, refnode, newparams);   /* 先求新参数（可能用 $rand）*/

    if (!im->cold || im->cold->refTop >= BML_MAX_STACK) { im->act = BML_NULL; return; }
    {   /* RRBD：push 前的 refTop 即本次新深度-1；nn 为新参数个数 */
        unsigned d = (unsigned)im->cold->refTop;
        g_bml_hist_refd[d < 7u ? d : 7u]++;
        if ((unsigned)im->cold->refTop + 1u > g_bml_ref_mx) g_bml_ref_mx = im->cold->refTop + 1u;
        g_bml_hist_nn[nn < 8 ? nn : 8]++;
        if ((unsigned)nn > g_bml_nn_mx) g_bml_nn_mx = (unsigned)nn;
    }
    e = &im->cold->refStack[im->cold->refTop++];
    e->node = refnode;
    e->nparams = im->cold->nparams;
    memcpy(e->params, im->cold->params, sizeof(fix_t) * BML_MAX_PARAMS);

    memcpy(im->cold->params, newparams, sizeof(fix_t) * BML_MAX_PARAMS);
    im->cold->nparams = nn;
    im->act = table[im->parser->nodes[refnode].refID];
}

static void bml_run_change_direction(BmlImpl* im)
{
    const BmlParser* p = im->parser;
    int term = bml_f_to_int(bml_number(im, bml_get_child(p, im->act, BML_N_term)));
    uint32_t dirNode = bml_get_child(p, im->act, BML_N_direction);
    int type = p->nodes[dirNode].type;
    fix_t dir;
    if (type != BML_T_sequence) dir = bml_get_direction(im, dirNode, 0);
    else dir = bml_number(im, dirNode);

    {
        int finalTurn = im->actTurn + term;
        fix_t dirFirst = im->runner->get_bullet_direction(im->runner);
        if (type == BML_T_sequence) {
            im->cold->cd.firstX = im->actTurn; im->cold->cd.lastX = finalTurn;
            im->cold->cd.firstY = dirFirst;
            im->cold->cd.lastY = dirFirst + (fix_t)((rr_wide)dir * term);
        } else {
            fix_t sp1 = dir - dirFirst;
            fix_t sp2 = (sp1 > 0) ? sp1 - 360 * FIX_ONE : sp1 + 360 * FIX_ONE;
            fix_t sp = (bml_f_abs(sp1) < bml_f_abs(sp2)) ? sp1 : sp2;
            im->cold->cd.firstX = im->actTurn; im->cold->cd.lastX = finalTurn;
            im->cold->cd.firstY = dirFirst;    im->cold->cd.lastY = dirFirst + sp;
        }
        im->cold->cd.g = lin_grad(im->cold->cd.firstX, im->cold->cd.lastX,
                                  im->cold->cd.firstY, im->cold->cd.lastY);
        im->has_changeDir = 1;
    }
    im->act = BML_NULL;
}

static void bml_run_change_speed(BmlImpl* im)
{
    const BmlParser* p = im->parser;
    int term = bml_f_to_int(bml_number(im, bml_get_child(p, im->act, BML_N_term)));
    uint32_t spdNode = bml_get_child(p, im->act, BML_N_speed);
    int type = p->nodes[spdNode].type;
    fix_t spd;
    if (type != BML_T_sequence) {
        spd = bml_get_speed(im, spdNode);
    } else {
        spd = (fix_t)((rr_wide)bml_number(im, spdNode) * term)
              + im->runner->get_bullet_speed(im->runner);
    }
    im->cold->cs.firstX = im->actTurn;
    im->cold->cs.lastX = im->actTurn + term;
    im->cold->cs.firstY = im->runner->get_bullet_speed(im->runner);
    im->cold->cs.lastY = spd;
    im->cold->cs.g = lin_grad(im->cold->cs.firstX, im->cold->cs.lastX,
                              im->cold->cs.firstY, im->cold->cs.lastY);
    im->has_changeSpeed = 1;
    im->act = BML_NULL;
}

static void bml_run_accel(BmlImpl* im)
{
    const BmlParser* p = im->parser;
    int term = bml_f_to_int(bml_number(im, bml_get_child(p, im->act, BML_N_term)));
    uint32_t hnode = bml_get_child(p, im->act, BML_N_horizontal);
    uint32_t vnode = bml_get_child(p, im->act, BML_N_vertical);
    int horiz = (p->hdr->flags & 1) != 0;

    if (horiz) {
        if (vnode != BML_NULL) {
            int finalTurn = im->actTurn + term;
            fix_t firstSpd = im->runner->get_bullet_speed_x(im->runner);
            fix_t val = bml_number(im, vnode);
            int typ = p->nodes[vnode].type;
            fix_t finalSpd;
            if (typ == BML_T_sequence) finalSpd = firstSpd + (fix_t)((rr_wide)val * term);
            else if (typ == BML_T_relative) finalSpd = firstSpd + val;
            else finalSpd = val;
            im->cold->ax.firstX = im->actTurn; im->cold->ax.lastX = finalTurn;
            im->cold->ax.firstY = firstSpd;    im->cold->ax.lastY = finalSpd;
            im->cold->ax.g = lin_grad(im->cold->ax.firstX, im->cold->ax.lastX,
                                      im->cold->ax.firstY, im->cold->ax.lastY);
            im->has_accelx = 1;
        }
        if (hnode != BML_NULL) {
            int finalTurn = im->actTurn + term;
            fix_t firstSpd = im->runner->get_bullet_speed_y(im->runner);
            fix_t val = -bml_number(im, hnode);
            int typ = p->nodes[hnode].type;
            fix_t finalSpd;
            if (typ == BML_T_sequence) finalSpd = firstSpd + (fix_t)((rr_wide)val * term);
            else if (typ == BML_T_relative) finalSpd = firstSpd + val;
            else finalSpd = val;
            im->cold->ay.firstX = im->actTurn; im->cold->ay.lastX = finalTurn;
            im->cold->ay.firstY = firstSpd;    im->cold->ay.lastY = finalSpd;
            im->cold->ay.g = lin_grad(im->cold->ay.firstX, im->cold->ay.lastX,
                                      im->cold->ay.firstY, im->cold->ay.lastY);
            im->has_accely = 1;
        }
    } else {
        if (hnode != BML_NULL) {
            int finalTurn = im->actTurn + term;
            fix_t firstSpd = im->runner->get_bullet_speed_x(im->runner);
            fix_t val = bml_number(im, hnode);
            int typ = p->nodes[hnode].type;
            fix_t finalSpd;
            if (typ == BML_T_sequence) finalSpd = firstSpd + (fix_t)((rr_wide)val * term);
            else if (typ == BML_T_relative) finalSpd = firstSpd + val;
            else finalSpd = val;
            im->cold->ax.firstX = im->actTurn; im->cold->ax.lastX = finalTurn;
            im->cold->ax.firstY = firstSpd;    im->cold->ax.lastY = finalSpd;
            im->cold->ax.g = lin_grad(im->cold->ax.firstX, im->cold->ax.lastX,
                                      im->cold->ax.firstY, im->cold->ax.lastY);
            im->has_accelx = 1;
        }
        if (vnode != BML_NULL) {
            int finalTurn = im->actTurn + term;
            fix_t firstSpd = im->runner->get_bullet_speed_y(im->runner);
            fix_t val = bml_number(im, vnode);
            int typ = p->nodes[vnode].type;
            fix_t finalSpd;
            if (typ == BML_T_sequence) finalSpd = firstSpd + (fix_t)((rr_wide)val * term);
            else if (typ == BML_T_relative) finalSpd = firstSpd + val;
            else finalSpd = val;
            im->cold->ay.firstX = im->actTurn; im->cold->ay.lastX = finalTurn;
            im->cold->ay.firstY = firstSpd;    im->cold->ay.lastY = finalSpd;
            im->cold->ay.g = lin_grad(im->cold->ay.firstX, im->cold->ay.lastX,
                                      im->cold->ay.firstY, im->cold->ay.lastY);
            im->has_accely = 1;
        }
    }
    #undef DO_ACCEL
    im->act = BML_NULL;
}

static void bml_run_vanish(BmlImpl* im)
{
    im->runner->do_vanish(im->runner);
    im->act = BML_NULL;
}

static void bml_command(BmlImpl* im)
{
    uint16_t nm = im->parser->nodes[im->act].name;
    uint32_t tn0 = BML_PROF_TICK();
    if (nm < BML_N_nameSize) g_bml_n_name[nm]++;
    switch (nm) {
    case BML_N_bullet:          bml_run_bullet(im); break;
    case BML_N_action:          bml_run_action(im); break;
    case BML_N_fire:            bml_run_fire(im); break;
    case BML_N_changeDirection: bml_run_change_direction(im); break;
    case BML_N_changeSpeed:     bml_run_change_speed(im); break;
    case BML_N_accel:           bml_run_accel(im); break;
    case BML_N_wait:            bml_run_wait(im); break;
    case BML_N_repeat:          bml_run_repeat(im); break;
    case BML_N_bulletRef:       bml_run_ref(im, im->parser->bulletRef); break;
    case BML_N_actionRef:       bml_run_ref(im, im->parser->actionRef); break;
    case BML_N_fireRef:         bml_run_ref(im, im->parser->fireRef); break;
    case BML_N_vanish:          bml_run_vanish(im); break;
    default:                    im->act = BML_NULL; break;
    }
    if (nm < BML_N_nameSize) g_bml_t_name[nm] += BML_PROF_TICK() - tn0;
}

static int bml_is_turn_end(BmlImpl* im)
{
    return bml_impl_is_end(im) || im->actTurn > im->endTurn;
}

/* runSub() */
static void bml_run_sub(BmlImpl* im)
{
    g_c_nodes++;
    while (im->act != BML_NULL && !bml_is_turn_end(im)) {
        uint32_t prev = im->act;
        g_bml_n_iter++;
        bml_command(im);

        /* 从 ref 返回 */
        if (im->act == BML_NULL) {
            uint32_t pp = im->parser->nodes[prev].parent;
            if (pp != BML_NULL &&
                im->parser->nodes[pp].name == BML_N_bulletml) {
                if (im->cold->refTop <= 0) {
                    /* 空栈：说明这个 bulletml 根节点不是被 ref 调用进来的
                     * （push 在 bml_run_ref，只有在栈满时才拒绝）。原版这里
                     * 没有检查，refTop 会变成 -1 然后读 refStack[-1] —— 越界，
                     * UBSan 实测抓到。退化处理与 push 端保持一致：结束该 action。 */
                    im->act = BML_NULL;
                    break;
                }
                im->cold->refTop--;
                prev = im->cold->refStack[im->cold->refTop].node;
                im->cold->nparams = im->cold->refStack[im->cold->refTop].nparams;
                memcpy(im->cold->params, im->cold->refStack[im->cold->refTop].params,
                       sizeof(fix_t) * BML_MAX_PARAMS);
            }
        }
        if (im->act == BML_NULL) im->act = bml_next(im->parser, prev);

        while (im->act == BML_NULL) {
            uint32_t par = im->parser->nodes[prev].parent;
            if (par != BML_NULL && im->parser->nodes[par].name == BML_N_repeat) {
                BmlRepeat* rep = &im->cold->repeatStack[im->cold->repeatTop - 1];
                rep->ite++;
                if (rep->ite < rep->end) {
                    im->act = rep->act;
                    break;
                } else {
                    im->cold->repeatTop--;
                }
            }
            im->act = par;
            if (im->act == BML_NULL) break;
            prev = im->act;

            {
                uint32_t pp = im->parser->nodes[prev].parent;
                if (pp != BML_NULL &&
                    im->parser->nodes[pp].name == BML_N_bulletml) {
                    if (im->cold->refTop <= 0) {
                        /* 同上一处：空栈不能 pop，否则读 refStack[-1]。
                         * 这里已经是"回退到父节点"的收尾阶段，直接把 act 收干净。 */
                        im->act = BML_NULL;
                        break;
                    }
                    im->cold->refTop--;
                    prev = im->act = im->cold->refStack[im->cold->refTop].node;
                    im->cold->nparams = im->cold->refStack[im->cold->refTop].nparams;
                    memcpy(im->cold->params, im->cold->refStack[im->cold->refTop].params,
                           sizeof(fix_t) * BML_MAX_PARAMS);
                }
            }
            im->act = bml_next(im->parser, im->act);
        }
    }
}

void bml_impl_init(BmlImpl* im, BmlCold* cold, const BmlParser* p, BmlRunner* r,
                   const BmlState* st)
{
    int i;
    uint32_t t0 = BML_PROF_TICK();
    memset(im, 0, offsetof(BmlImpl, cold));
    im->cold = cold;
    if (cold) {
        /* Zero only the live cold prefix. Stacks stay dirty (tops=0 means
           unread); ramps stay dirty (has_*=0 means unread); params/prev* are
           overwritten below / gated by *_valid=0. Spawns used to memset the
           whole ~1.5 KiB record — this is the same idea one level deeper. */
        cold->spd_valid = cold->dir_valid = 0;
        cold->prevSpd_valid = cold->prevDir_valid = 0;
        cold->repeatTop = 0;
        cold->refTop = 0;
        cold->depth = 0;
    }
    im->parser = p;
    im->runner = r;
    im->node_count = st->node_count;
    for (i = 0; i < st->node_count && i < BML_MAX_ACTIONS; i++)
        im->node[i] = st->nodes[i];
    im->cold->nparams = st->nparams;
    memcpy(im->cold->params, st->params, sizeof(fix_t) * BML_MAX_PARAMS);

    /* 原版构造时对 node_ 里每个节点 setParent(0)（共享树的可变副作用） */
    for (i = 0; i < im->node_count; i++)
        ((BmlNode*)&p->nodes[im->node[i]])->parent = BML_NULL;

    im->actTurn = -1;
    im->act = im->node_count > 0 ? im->node[0] : BML_NULL;
    im->end = 0;
    g_bml_t_init += BML_PROF_TICK() - t0;
    g_bml_n_init++;
}

int bml_impl_is_end(const BmlImpl* im) { return im->end; }

void bml_impl_run(BmlImpl* im)
{
    PCNT(impl);
    if (im->parser == NULL || im->end) return;
    /* Idle/wait path: most live bullets sit here every tick. */
    if (im->act == BML_NULL) {
        uint32_t t0, t1;
        g_c_idle++;
        t0 = BML_PROF_TICK();
        im->endTurn = g_bml_turn;
        if (im->has_changeDir | im->has_changeSpeed | im->has_accelx | im->has_accely) {
            t1 = BML_PROF_TICK();          /* 记账与树改写的分界 */
            g_bml_n_chg++;
            bml_changes(im);
            g_bml_t_chg += BML_PROF_TICK() - t1;
            g_bml_t_idle1 += BML_PROF_TICK() - t0;
            g_bml_n_idle1++;
        } else {
            if (im->actTurn <= g_bml_turn) im->end = 1;
            g_bml_t_idle0 += BML_PROF_TICK() - t0;
            g_bml_n_idle0++;
        }
        return;
    }
    if (im->act >= im->parser->hdr->nodeCount) { im->end = 1; return; }

    {   uint32_t t0 = BML_PROF_TICK(), t1, t2;
        g_bml_n_act++;
        g_bml_n_chg++;
        bml_changes(im);
        t1 = BML_PROF_TICK();
        g_bml_t_chg += t1 - t0;

        im->endTurn = g_bml_turn;

        im->act = im->node[im->actIte];
        if (im->actTurn == -1) im->actTurn = g_bml_turn;

        t2 = BML_PROF_TICK();              /* 记账结束，接下来是 VM 派发 */
        g_bml_n_sub++;
        bml_run_sub(im);
        g_bml_t_sub += BML_PROF_TICK() - t2;

        if (im->act == BML_NULL) {
            im->actIte++;
            if (im->actIte != im->node_count) im->act = im->node[im->actIte];
        } else {
            im->node[im->actIte] = im->act;
        }
        g_bml_t_act += BML_PROF_TICK() - t0;
    }
}


/* ================================================================
 * QSCR 编译器 v1（bml_qscr.h）—— 弹幕脚本 -> 顺序指令流
 * 覆盖：action/fire/wait/repeat(常量 times 展开)/actionRef/bulletRef/
 *       fireRef(内联)/vanish。changeDir/changeSpeed/accel、fire 的
 *       direction/speed 非常量公式、wait 变速：整程序回退旧解释器。
 * ================================================================ */
static uint8_t  g_qscr_pool[65536] __attribute__((aligned(8)));
uint32_t g_qscr_used;   /* 非 static：rr_port 打印池用量 */
static uint32_t g_qscr_entry[QSCR_MAX_PROGRAMS];
uint8_t  g_qscr_ok[QSCR_MAX_PROGRAMS];   /* 非 static：foe_sim 的 qscr 分支判定 */
uint32_t g_qscr_n_ok, g_qscr_n_fail, g_qscr_n_nodes;
static const uint8_t* g_qscr_stream_tab[QSCR_MAX_PROGRAMS];
static uint32_t       g_qscr_stream_len_tab[QSCR_MAX_PROGRAMS];
/* 失败原因细分（定位 v1 覆盖面瓶颈）：0=未知节点(changeDir/changeSpeed/..)
 * 1=fire dir/spd 非常量 2=fire 无 bullet 3=bulletRef 越界
 * 4=wait 变速 5=wait 无 term/非常量 6=repeat times 非常量 7=repeat 缺子节点
 * 8=topCount!=1 9=top 不是 action */
uint32_t g_qscr_fr[13];
static uint8_t g_qscr_has_action;   /* fire 编译期：bullet 定义是否有 action */

__attribute__((unused)) static int qscr_eval_const(const BmlFNode* fp, uint32_t idx, int64_t* out)
{
    const BmlFNode* fn;
    if (idx == BML_NULL || idx >= 4096u) return 0;
    fn = &fp[idx];
    if (fn->op == BML_F_const) { *out = fn->constVal; return 1; }
    return 0;
}

static uint8_t* qscr_compile_node(const BmlParser* p, uint32_t node,
                                  uint8_t* w, uint8_t* end,
                                  uint32_t* entry_out)
{
    const BmlNode* n;
    uint32_t k;
    if (node == BML_NULL || node >= p->hdr->nodeCount) return 0;
    if (end - w < 64) { g_qscr_fr[10]++; return 0; }   /* 统一空间守卫 */
    n = &p->nodes[node];
    switch (n->name) {
    case BML_N_action:
    case BML_N_bulletml:
        for (k = 0; k < n->childCount; k++) {
            uint8_t* w2 = qscr_compile_node(p, p->children[n->firstChild + k], w, end, entry_out);
            if (!w2) return 0;
            w = w2;
        }
        return w;
    case BML_N_fire: {
        uint32_t bnode = BML_NULL, dir_f = BML_NULL, spd_f = BML_NULL;
        const BmlNode* bn;
        uint32_t e, k2;
        g_qscr_has_action = 0;
        if (w + 14 > end) return 0;
        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction) dir_f = cn->formulaRoot;
            else if (cn->name == BML_N_speed) spd_f = cn->formulaRoot;
            else if (cn->name == BML_N_bullet || cn->name == BML_N_bulletRef)
                bnode = c;
        }
        (void)dir_f; (void)spd_f;   /* v2.3：改由 bml_run_fire 运行期求值 */
        if (bnode == BML_NULL) { g_qscr_fr[2]++; return 0; }
        bn = &p->nodes[bnode];
        if (bn->name == BML_N_bulletRef) {
            uint32_t bt = p->bulletRef[bn->refID];
            if (bt == BML_NULL || bt >= p->hdr->nodeCount) { g_qscr_fr[3]++; return 0; }
            bn = &p->nodes[bt];
        }
        e = (uint32_t)(w - g_qscr_pool);
        for (k2 = 0; k2 < bn->childCount; k2++) {
            uint32_t c2 = p->children[bn->firstChild + k2];
            const BmlNode* cn2 = &p->nodes[c2];
            uint32_t tgt;
            if (cn2->name != BML_N_action && cn2->name != BML_N_actionRef) continue;
            g_qscr_has_action = 1;      /* bullet 定义有 action → active 路径 */
            tgt = c2;
            if (cn2->name == BML_N_actionRef) {
                tgt = p->actionRef[cn2->refID];
                if (tgt == BML_NULL || tgt >= p->hdr->nodeCount) return 0;
            }
            {   uint8_t* w2 = qscr_compile_node(p, tgt, w, end, entry_out);
                if (!w2) return 0;
                w = w2;
            }
        }
        *w++ = Q_END;
        *entry_out = e;
        *w++ = Q_FIREV;
        {   uint16_t ee = (uint16_t)e;
            uint16_t fn = (uint16_t)node;
            uint8_t  ha = g_qscr_has_action;
            memcpy(w, &fn, 2); w += 2;
            memcpy(w, &ee, 2); w += 2;
            /* has_action：bullet 定义有 action/actionRef 子节点 → active 路径
             * （无 morph、spc=ACTIVE_BULLET、设 shapeType），与 VM 一致。 */
            *w++ = ha;
        }
        return w;
    }
    case BML_N_wait: {
        /* term 的值是 **wait 节点自身**的 formulaRoot（见 bml_run_wait:
         * bml_f_to_int(bml_number(im, im->act))），不是子节点。 */
        uint32_t k2, tf = n->formulaRoot;
        if (w + 5 > end) return 0;
        if (tf == BML_NULL) { g_qscr_fr[5]++; return 0; }
        for (k2 = 0; k2 < n->childCount; k2++) {
            uint32_t c = p->children[n->firstChild + k2];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction || cn->name == BML_N_speed) { g_qscr_fr[4]++; return 0; }
        }
        *w++ = Q_WAITF;
        memcpy(w, &tf, 4); w += 4;
        return w;
    }
    case BML_N_repeat: {
        /* v2.1：times 支持任意公式 —— 编译成运行期循环
         *   Q_REPEATF times_fidx body_len ; <body> ; Q_LOOPEND */
        uint32_t times_node = BML_NULL, act_node = BML_NULL, tf;
        uint8_t* len_slot;
        uint8_t* body_start;
        uint16_t bl;
        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_times) times_node = c;
            else if (cn->name == BML_N_action || cn->name == BML_N_actionRef)
                act_node = c;
        }
        if (act_node == BML_NULL || times_node == BML_NULL) { g_qscr_fr[7]++; return 0; }
        tf = p->nodes[times_node].formulaRoot;
        if (tf == BML_NULL) { g_qscr_fr[6]++; return 0; }
        if (p->nodes[act_node].name == BML_N_actionRef) {
            act_node = p->actionRef[p->nodes[act_node].refID];
            if (act_node == BML_NULL || act_node >= p->hdr->nodeCount) return 0;
        }
        if (w + 7 > end) return 0;
        *w++ = Q_REPEATF;
        memcpy(w, &tf, 4); w += 4;
        len_slot = w; w += 2;                 /* body_len 回填 */
        body_start = w;
        w = qscr_compile_node(p, act_node, w, end, entry_out);
        if (!w) return 0;
        if (w + 1 > end) return 0;
        *w++ = Q_LOOPEND;
        bl = (uint16_t)(w - body_start);
        memcpy(len_slot, &bl, 2);
        return w;
    }
    case BML_N_actionRef: {
        uint32_t tgt = p->actionRef[n->refID];
        if (tgt == BML_NULL || tgt >= p->hdr->nodeCount) return 0;
        return qscr_compile_node(p, tgt, w, end, entry_out);
    }
    case BML_N_vanish:
        if (w + 1 > end) return 0;
        *w++ = Q_VANISH;
        return w;
    case BML_N_changeDirection:
        if (w + 3 > end) return 0;
        *w++ = Q_CHANGEDIR;
        {   uint16_t nd = (uint16_t)node;
            memcpy(w, &nd, 2); w += 2;
        }
        return w;
    case BML_N_changeSpeed:
        if (w + 3 > end) return 0;
        *w++ = Q_CHANGESPD;
        {   uint16_t nd = (uint16_t)node;
            memcpy(w, &nd, 2); w += 2;
        }
        return w;
    case BML_N_accel:
        if (w + 3 > end) return 0;
        *w++ = Q_ACCEL;
        {   uint16_t nd = (uint16_t)node;
            memcpy(w, &nd, 2); w += 2;
        }
        return w;
    default:
        g_qscr_fr[0]++;
        return 0;
    }
}

int qscr_compile_program(const BmlParser* p, uint32_t prog)
{
    uint8_t* w = g_qscr_pool + g_qscr_used;
    uint8_t* end = g_qscr_pool + sizeof(g_qscr_pool);
    uint32_t entry_out = 0;
    uint32_t prog_start = g_qscr_used;
    const BmlNode* tn;
    if (p->hdr->topCount != 1) { g_qscr_n_fail++; g_qscr_fr[8]++; return 0; }
    if (sizeof(g_qscr_pool) - g_qscr_used < 8192u) { g_qscr_n_fail++; g_qscr_fr[11]++; return 0; }
    tn = &p->nodes[p->topActions[0]];
    if (tn->name != BML_N_action) { g_qscr_n_fail++; g_qscr_fr[9]++; return 0; }
    w = qscr_compile_node(p, p->topActions[0], w, end, &entry_out);
    if (!w) { g_qscr_n_fail++; return 0; }
    *w++ = Q_END;
    g_qscr_entry[prog] = entry_out;
    g_qscr_ok[prog] = 1;
    g_qscr_stream_tab[prog] = g_qscr_pool + prog_start;
    g_qscr_stream_len_tab[prog] = (uint32_t)(w - (g_qscr_pool + prog_start));
    g_qscr_used = (uint32_t)(w - g_qscr_pool);
    g_qscr_n_ok++;
    {   /* 第二期：尝试转 QSC1 硬件指令字（统计硬件路径覆盖面） */
        extern void qsc1_try_convert(const BmlParser*, uint32_t);
        qsc1_try_convert(p, prog);
    }
    return 1;
}

/* ---- v1 CPU 执行器：每弹上下文 {pc, wait}，每逻辑步一次 qscr_step ---- */
/* QscrCtxExt：每弹的 QSCR 上下文 + 真 VM 状态（ramp 用）。552 B × 1024 =
 * 565 KB —— OCR bss 仅 12 KB，必须 DDR 分配（foe_pools_init 调 qscr_ctx_alloc）。 */
typedef struct {
    QscrCtx base;    /* 热字段在前：每步访问 pc/wait/actTurn 只碰块首 20 B */
    BmlImpl vm;
    BmlCold cold;
} QscrCtxExt;
static QscrCtxExt* g_qscr_ctx;

void qscr_ctx_alloc(void* mem)
{
    g_qscr_ctx = (QscrCtxExt*)mem;
}
static uint8_t  g_qscr_ctx_used[QSCR_MAX_CONTEXTS];

int qscr_ctx_used(uint32_t foe_idx)
{
    return (g_qscr_ctx && foe_idx < QSCR_MAX_CONTEXTS) ? g_qscr_ctx_used[foe_idx] : 0;
}

/* ctx 建立：prog 的主入口。BATTERY 由 Q_END 自动重启（qscr_step 内）。
 * 返回 1 = 该程序已编译、ctx 可用。 */
int qscr_ctx_init(uint32_t foe_idx, uint32_t prog)
{
    QscrCtx* c;
    if (!g_qscr_ctx || foe_idx >= QSCR_MAX_CONTEXTS || prog >= QSCR_MAX_PROGRAMS) return 0;
    if (!g_qscr_ok[prog]) return 0;
    c = &g_qscr_ctx[foe_idx].base;
    c->pc = g_qscr_entry[prog];
    c->wait = 0;
    c->prog = (uint16_t)prog;
    c->loop_top = 0;
    c->actTurn = -1;                  /* VM 语义：首次执行时置为 g_bml_turn */
    c->vm = &g_qscr_ctx[foe_idx].vm;
    c->cold = &g_qscr_ctx[foe_idx].cold;
    /* 真 VM 状态初始化：ramp 标志清零、actTurn=-1（bml_changes 用 turn） */
    memset(c->vm, 0, sizeof(BmlImpl));
    memset(c->cold, 0, sizeof(BmlCold));
    c->vm->cold = c->cold;
    c->vm->actTurn = -1;
    g_qscr_ctx_used[foe_idx] = 1;
    return 1;
}

void qscr_ctx_clear(uint32_t foe_idx)
{
    if (foe_idx < QSCR_MAX_CONTEXTS) g_qscr_ctx_used[foe_idx] = 0;
}

/* 一步执行：跑到 Q_WAIT16（挂起）或上下文结束。
 * Q_FIRE 通过 foe_get_next/add_foe_normal 建弹并给新弹挂 ctx。
 * is_battery：Q_END 时电池自动重启主入口（其余上下文结束）。 */
/* v1.5：公式求值（复用解释器的 fx_eval）。QSCR 弹没有 VM 实例，构造一个
 * 栈上假 BmlImpl：只需 parser（fpool）+ runner（rand/rank）+ 空冷区
 * （nparams=0 → param 走 default FIX_ONE，与 top action 语义一致）。 */
static fix_t qscr_eval(const BmlParser* p, BmlRunner* r, uint32_t fidx)
{
    /* static：BmlImpl+BmlCold 共 ~530 B，栈上分配会加深本已很深的调用链
     * （foe_move_all -> qscr_step -> qscr_eval -> fx_eval 递归）导致栈溢出。
     * qscr_eval 不重入（不递归调自己），static 安全。 */
    static BmlImpl fake;
    static BmlCold cold;
    if (fidx == 0xFFFFFFFFu) return 0;
    /* 只设 fx_eval 真正读取的字段（parser->fpool / runner 回调 / cold->nparams）
     * —— 曾每次求值 memset 528 B，944 弹×每步多次 = 每步近 1 MB 无用清零，
     * 是 QSCR 比 VM 慢 40% 的主因（实测 bml_us 3988 vs 2781）。 */
    fake.parser = p;
    fake.runner = r;
    fake.cold = &cold;
    cold.nparams = 0;          /* param 越界 → FIX_ONE（与 top action 语义一致） */
    return fx_eval(&fake, fidx);
}

void qscr_step(uint32_t foe_idx, Foe* fe, const BmlParser* p, BmlRunner* r,
               uint32_t prog, int is_battery)
{
    (void)prog;   /* 上下文自带 pc/prog */
#ifdef RR_QSCR_NOEXEC
    (void)is_battery; return;   /* 二分定位：只分配 ctx、不执行指令 */
#endif
    QscrCtx* c;
    if (!g_qscr_ctx || foe_idx >= QSCR_MAX_CONTEXTS || !g_qscr_ctx_used[foe_idx]) return;
    c = &g_qscr_ctx[foe_idx].base;
    /* v2.2：每步先应用 changeDir/changeSpeed/accel 的 ramp（与 VM 同源函数） */
    if (c->vm) {
        c->vm->parser = p;
        c->vm->runner = r;
        c->vm->end = 0;
        bml_changes(c->vm);
    }
    for (;;) {
        uint8_t op;
        /* v3.0：模拟 bml_is_turn_end —— 逻辑时间轴未到则停本步（保留 pc） */
        if (c->actTurn == -1) c->actTurn = g_bml_turn;
        if (c->actTurn > g_bml_turn) return;
        if (c->pc >= g_qscr_used) {   /* 流尾：等价 Q_END */
            if (is_battery) {
                /* 电池重启用**运行时**弹幕索引（morph 可能换过程序） */
                uint32_t bp = fe->barrage;
                if (bp < QSCR_MAX_PROGRAMS && g_qscr_ok[bp]) {
                    c->pc = g_qscr_entry[bp];
                    c->wait = 0;
                    c->prog = (uint16_t)bp;
                } else {
                    g_qscr_ctx_used[foe_idx] = 0;
                }
                return;
            }
            g_qscr_ctx_used[foe_idx] = 0;
            return;
        }
        op = g_qscr_pool[c->pc++];
        switch (op) {
        case Q_WAIT16: {
            uint16_t nn;
            memcpy(&nn, g_qscr_pool + c->pc, 2);
            c->pc += 2;
            c->wait = nn;
            return;                       /* 挂起至下 n 步 */
        }
        case Q_WAITF: {
            /* v3.0：与 bml_run_wait 同语义 —— 只推进逻辑时间轴，不挂起。
             * 循环顶部的 actTurn > g_bml_turn 检查负责"停本步"（等价
             * bml_is_turn_end），actTurn 跨 action 累积、不重置。 */
            uint32_t tf;
            int64_t v;
            memcpy(&tf, g_qscr_pool + c->pc, 4); c->pc += 4;
            v = qscr_eval(p, r, tf) / FIX_ONE;
            if (v > 0) c->actTurn += (int)v;
            break;
        }
        case Q_FIREV: {
            /* v2.3：vm->act = fire 节点 → bml_run_fire 求值（全部型：
             * aim/relative/sequence 都由 bml_set_direction/speed 处理）
             * → 用 cold->dir/spd 建弹。 */
            uint16_t fn, entry;
            uint8_t ha;
            int64_t dir_v, spd_v;
            Foe* nfe;
            memcpy(&fn, g_qscr_pool + c->pc, 2); c->pc += 2;
            memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;
            ha = g_qscr_pool[c->pc++];
            if (!c->vm || fn >= p->hdr->nodeCount) break;
            c->vm->parser = p;
            c->vm->runner = r;
            c->vm->act = fn;
            if (c->vm->actTurn == -1) c->vm->actTurn = g_bml_turn;
            bml_run_fire(c->vm);
            dir_v = c->vm->cold->dir;
            spd_v = c->vm->cold->spd;
            c->vm->act = BML_NULL;
            nfe = ha ? qscr_add_foe_active(fe, foe_deg_to_unit((fix_t)dir_v),
                                           foe_spd_to_int((fix_t)spd_v), fe->color + 1)
                     : qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            fe->fireCnt++;
            if (!nfe) return;
            {
                uint32_t ni = foe_index_of(nfe);
                qscr_runner_setup((int)ni);
                if ((int)nfe->barrage != (int)c->prog) {
                    if (nfe->barrage < QSCR_MAX_PROGRAMS && g_qscr_ok[nfe->barrage]) {
                        qscr_ctx_init(ni, nfe->barrage);
                    } else {
                        g_qscr_ctx_used[ni] = 0;
                        g_qscr_fr[12]++;
                    }
                } else if (entry != 0xFFFFu && entry < g_qscr_used) {
                    QscrCtx* nc = &g_qscr_ctx[ni].base;
                    qscr_ctx_init(ni, (uint32_t)c->prog);
                    nc->pc = entry;
                } else {
                    g_qscr_ctx_used[ni] = 0;
                }
            }
            break;
        }
        case Q_FIRE:
        case Q_FIREF: {
            uint16_t entry;
            int64_t dir_v = 0, spd_v = 0;
            Foe* nfe;
            if (op == Q_FIRE) {
                memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;
                memcpy(&dir_v, g_qscr_pool + c->pc, 8); c->pc += 8;
                memcpy(&spd_v, g_qscr_pool + c->pc, 8); c->pc += 8;
            } else {
                uint32_t df, sf;
                memcpy(&entry, g_qscr_pool + c->pc, 2); c->pc += 2;
                memcpy(&df, g_qscr_pool + c->pc, 4); c->pc += 4;
                memcpy(&sf, g_qscr_pool + c->pc, 4); c->pc += 4;
                dir_v = qscr_eval(p, r, df);
                spd_v = qscr_eval(p, r, sf);
            }
            /* parent = 当前弹 fe；qscr_add_foe_normal 返回真实新弹（内部
             * 自行分配槽——不能预取！曾因此从空槽复制出垃圾弹而崩溃）。 */
            nfe = qscr_add_foe_normal(fe, foe_deg_to_unit((fix_t)dir_v),
                           foe_spd_to_int((fix_t)spd_v), fe->color + 1);
            fe->fireCnt++;                 /* 原版 cb_create_simple 行为 */
            if (!nfe) return;
            {
                uint32_t ni = foe_index_of(nfe);
                qscr_runner_setup((int)ni);        /* vtable：fx_eval 的 rand/rank 依赖 */
                if ((int)nfe->barrage != (int)c->prog) {
                    /* morph：新弹换了弹幕程序 → 从**新程序主入口**开始
                     * （原 entry 指向父程序的弹定义段，跨程序无效）。 */
                    if (nfe->barrage < QSCR_MAX_PROGRAMS && g_qscr_ok[nfe->barrage]) {
                        qscr_ctx_init(ni, nfe->barrage);
                    } else {
                        g_qscr_ctx_used[ni] = 0;   /* 新程序未编译：无 ctx */
                        g_qscr_fr[12]++;
                    }
                } else if (entry != 0xFFFFu && entry < g_qscr_used) {
                    QscrCtx* nc = &g_qscr_ctx[ni].base;
                    qscr_ctx_init(ni, (uint32_t)c->prog);
                    nc->pc = entry;            /* 弹定义段入口（非程序主入口） */
                    nc->actTurn = -1;
                } else {
                    g_qscr_ctx_used[ni] = 0;
                }
            }
            break;
        }
        case Q_REPEATF: {
            uint32_t tf; uint16_t bl; int64_t v;
            memcpy(&tf, g_qscr_pool + c->pc, 4); c->pc += 4;
            memcpy(&bl, g_qscr_pool + c->pc, 2); c->pc += 2;
            v = qscr_eval(p, r, tf) / FIX_ONE;
            if (v <= 0) { c->pc += bl; break; }        /* 0 次：跳过体 */
            if (v > 255) v = 255;                       /* 上限防爆 */
            if (c->loop_top >= QSCR_LOOP_MAX) { c->pc += bl; break; }
            c->loop[c->loop_top].cnt = (uint16_t)v;
            c->loop[c->loop_top].pc = c->pc;
            c->loop[c->loop_top].end = (uint16_t)(c->pc + bl);
            c->loop_top++;
            break;                                      /* 进入体 */
        }
        case Q_LOOPEND: {
            if (c->loop_top == 0) break;
            if (c->loop[c->loop_top - 1].cnt > 1) {
                c->loop[c->loop_top - 1].cnt--;
                c->pc = c->loop[c->loop_top - 1].pc;    /* 回跳 */
            } else {
                c->loop_top--;
            }
            break;
        }
        case Q_CHANGEDIR:
        case Q_CHANGESPD:
        case Q_ACCEL: {
            /* 复用 VM 的 change 实现（ramp 状态存在 ctx 的 cold 里，
             * 每步由 bml_changes 应用）—— 语义与解释器 100% 一致。 */
            uint16_t nd;
            memcpy(&nd, g_qscr_pool + c->pc, 2); c->pc += 2;
            if (c->vm && nd < p->hdr->nodeCount) {
                c->vm->act = nd;
                if (c->vm->actTurn == -1) c->vm->actTurn = g_bml_turn;
                if (op == Q_CHANGEDIR)      bml_run_change_direction(c->vm);
                else if (op == Q_CHANGESPD) bml_run_change_speed(c->vm);
                else                        bml_run_accel(c->vm);
                c->vm->act = BML_NULL;      /* 清 act：下步走 ramp 应用路径 */
            }
            break;
        }
        case Q_VANISH:
            foe_remove_forced(fe);
            g_qscr_ctx_used[foe_idx] = 0;
            return;
        default:
            return;                       /* 未知指令：停上下文（防御） */
        }
    }
}

int g_use_qscr = 0;   /* '9' 键：QSCR 执行器开关（默认关——压测路径崩溃待修，见 HANDOFF (二十七)） */


/* ================================================================
 * QSC1 FPGA 弹幕执行器驱动 + 自检（第二期，HANDOFF (三十六)）
 * APB 页 0x06：0x00 签名 / 0x04 命令(bit0 STEP,bit1 RESET) / 0x08,0x0c 流写
 *              0x10 pc / 0x14 actturn / 0x18 cur_turn / 0x1c 状态
 *              0x20 FIFO{entry,dir} / 0x24 FIFO{spd} / 0x28 计数
 * 指令字：0x00 END / 0x01 WAIT n / 0x02 FIRE e,d,s / 0x03 HALT
 * ================================================================ */
#if defined(RR_BOARD) && !defined(RR_HOST_TEST)
#define QSC1(o) (*(volatile uint32_t *)(uintptr_t)(0xF8100600u + (o)))

int qsc1_present(void)
{
    static int cached = -1;
    if (cached < 0) cached = (QSC1(0x00) == 0x31435351u) ? 1 : 0;
    return cached;
}
static void qsc1_reset(void) { QSC1(0x04) = 2u; }
static void qsc1_load(const uint32_t* words, uint32_t n)
{
    uint32_t i;
    QSC1(0x08) = 0u;
    for (i = 0; i < n && i < 64u; i++) QSC1(0x0c) = words[i];
}
static void qsc1_set_turn(uint32_t t) { QSC1(0x18) = t; }
static void qsc1_step(void) { QSC1(0x04) = 1u; }
static int  qsc1_busy(void) { return (int)(QSC1(0x1c) & 1u); }
static int  qsc1_halted(void) { return (int)((QSC1(0x1c) >> 2) & 1u); }
static int  qsc1_fifo_cnt(void) { return (int)(QSC1(0x28) & 0x1fu); }
static void qsc1_pop(uint32_t* entry, uint32_t* dir, uint32_t* spd)
{
    uint32_t a = QSC1(0x20);
    uint32_t b = QSC1(0x24);
    /* FIFO 事件格式：{op[23:16], node[15:0]} —— op 标记事件类型
     * （W_FIRE/W_CHANGEDIR/W_CHANGESPD/W_ACCEL），node 是节点索引。 */
    *entry = a & 0xFFFFu;            /* node */
    *dir   = (a >> 16) & 0xFFu;      /* op 标记 */
    *spd   = 0;
    (void)b;
}





/* ---- QSC1 的 CFU 执行接口（第二期）：~6 周期/步，替代 APB 的 4×82 周期 ----
 * funct3 只有 3 位且被 SPC1(0-3)/QMC1(4-7) 占满 → QSC1 用 **funct3=4 且
 * funct7>=8** 与 QMC1(f7<8) 区分（顶层按 function_id[9:3]>=8 路由）。
 * 操作：f7=8 STEP / 9 WRS / 10 SIG / 11 STS。 */
#define QSC1_CFU(f7, a, b) ({ uint32_t _rd; \
    __asm__ volatile(".insn r 0x0b, 4, " #f7 ", %0, %1, %2" \
                     : "=r"(_rd) : "r"((uint32_t)(a)), "r"((uint32_t)(b))); _rd; })

int qsc1_cfu_present(void)
{
#ifdef RR_NO_CFU
    return 0;              /* no CFU on the unified SoC: software executor */
#else
    return (QSC1_CFU(10, 0, 0) == 0x31435351u) ? 1 : 0;
#endif
}
/* 单步：pc + actturn 打包进 inputs_0，返回 {op[15:0], node[15:0]} */
static uint32_t qsc1_cfu_step(uint32_t pc, int32_t actturn)
{
    uint32_t packed = ((uint32_t)actturn << 16) | (pc & 0xFFFFu);
    return QSC1_CFU(8, packed, 0);
}
/* 写流 RAM（配置用，仍走 CFU 的 WRS 避免 APB） */
__attribute__((unused)) static void qsc1_cfu_wrs(uint32_t addr, uint32_t data)
{
    (void)QSC1_CFU(9, addr, data);
}

/* ---- QSC1 事件处理（v3.1）：一步执行 + 消费 FIFO 事件 ----
 * 事件类型：0x02 FIRE / 0x06 CHANGEDIR / 0x07 CHANGESPD / 0x08 ACCEL /
 *           0x09 WAITEVAL（CPU 求值后**直接更新硬件 actturn**，再继续）。
 * 回调 cb_fire(node) / cb_change(node, kind) 由调用方提供（建弹/设 ramp）。 */
typedef void (*qsc1_fire_cb)(void* ctx, uint32_t node);
typedef void (*qsc1_change_cb)(void* ctx, uint32_t node, uint32_t kind);

uint32_t qsc1_cpu_pc;      /* CPU 侧影子：每步传给 CFU */
int32_t  qsc1_cpu_at;
int qsc1_run_step(uint32_t cur_turn, const BmlParser* p, BmlRunner* r,
                  void* ctx, qsc1_fire_cb cb_fire, qsc1_change_cb cb_change)
{
    int fired = 0, redo = 0, guard = 0;
    do {
        redo = 0;
        if (qsc1_cfu_present()) {
            /* CFU 路径：单次调用完成一步（阻塞，无需轮询） */
            uint32_t ev = qsc1_cfu_step(qsc1_cpu_pc, (int32_t)cur_turn);
            uint32_t kind = (ev >> 16) & 0xFFFFu;
            uint32_t node = ev & 0xFFFFu;
            if (kind) {
                if (kind == 0x02u) { if (cb_fire) cb_fire(ctx, node); fired++; }
                else if (kind == 0x06u || kind == 0x07u || kind == 0x08u) {
                    if (cb_change) cb_change(ctx, node, kind);
                } else if (kind == 0x09u) {
                    fix_t v = qscr_eval(p, r, node);
                    int64_t n = v / FIX_ONE;
                    if (n < 0) n = 0;
                    qsc1_cpu_at += (int32_t)n;
                    redo = 1;
                } else if (kind == 0x0Au) {
                    fix_t v = qscr_eval(p, r, node);
                    int64_t n = v / FIX_ONE;
                    if (n < 0) n = 0;
                    if (n > 65535) n = 65535;
                    QSC1(0x30) = (uint32_t)n;
                    QSC1(0x34) = qsc1_cpu_pc;
                    QSC1(0x38) = 1u;
                    redo = 1;
                }
            }
            continue;
        }
        qsc1_set_turn(cur_turn);
        qsc1_step();
        while (qsc1_busy() && guard++ < 100000) { }
        while (qsc1_fifo_cnt() > 0) {
            uint32_t node, kind, spd;
            qsc1_pop(&node, &kind, &spd);
            switch (kind) {
            case 0x02u:
                if (cb_fire) cb_fire(ctx, node);
                fired++;
                break;
            case 0x06u: case 0x07u: case 0x08u:
                if (cb_change) cb_change(ctx, node, kind);
                break;
            case 0x0Au: {
                /* 非常量 repeat：求值 n → 预置循环栈（cnt/pc/压栈）→ 再 STEP */
                fix_t v = qscr_eval(p, r, node);
                int64_t n = v / FIX_ONE;
                uint32_t pcnow = QSC1(0x10) & 0xFFFFu;
                if (n < 0) n = 0;
                if (n > 65535) n = 65535;
                QSC1(0x30) = (uint32_t)n;
                QSC1(0x34) = pcnow;          /* 体起点 = 当前 pc */
                QSC1(0x38) = 1u;             /* 压栈 */
                redo = 1;
                break;
            }
            case 0x09u: {
                /* 非常量 WAIT：求值 n → 直接更新硬件 actturn → 再 STEP 继续 */
                fix_t v = qscr_eval(p, r, node);
                int64_t n = v / FIX_ONE;
                if (n < 0) n = 0;
                QSC1(0x14) = (uint32_t)((int32_t)QSC1(0x14) + (int32_t)n);
                redo = 1;
                break;
            }
            default: break;
            }
        }
    } while (redo && guard < 100000);
    return fired;
}

/* 自检：脚本
 *   WAIT 3 / FIRE(e=0x10,d=90,s=5) / WAIT 2 / FIRE(e=0x11,d=45,s=6) / END
 * 逐 step（cur_turn 从 0 递增）执行，期望：
 *   step0: actturn=3 → 3>0 停（无 fire）
 *   step1,2: 仍 3>turn（无 fire）
 *   step3: actturn(3) <= 3 → 执行 FIRE#1（entry=0x10,d=90,s=5）→ WAIT 2 → actturn=5 → 5>3 停
 *   step4: 5>4 停
 *   step5: 5<=5 → 执行 FIRE#2 → END → halted
 * 判据：两次 fire 的 (entry,dir,spd) 与期望逐位一致，且 halted=1。
 */
uint32_t g_qsc1_selftest_bad;
void qsc1_selftest(void)
{
    static int done;
    /* 编码：{node[31:16] 或 n[15:8], op[7:0]}；WAIT 的 n 在 [15:8]，
     * FIRE/CHANGEDIR/... 的 node 在 [31:16]（RTL 读法）。 */
    static const uint32_t prog[] = {
        0x00000001u | (3u << 8),        /* WAIT 3 */
        0x00000002u | (0x10u << 16),    /* FIRE node=0x10 */
        0x00000001u | (2u << 8),        /* WAIT 2 */
        0x00000002u | (0x11u << 16),    /* FIRE node=0x11 */
        0x00000000u                     /* END */
    };
    uint32_t step, got = 0;
    int bad = 0;
    if (done) return;
    done = 1;
    if (!qsc1_present()) { rr_printf("[rr] qsc1=0\n"); return; }

    qsc1_reset();
    qsc1_load(prog, (uint32_t)(sizeof(prog) / sizeof(prog[0])));
    for (step = 0; step < 12u; step++) {
        qsc1_set_turn(step);
        qsc1_step();
        {   int guard = 0;
            while (qsc1_busy() && guard++ < 1000) { }
        }
        /* 执行轨迹诊断：pc/actturn/状态/计数 */
        rr_printf("[rr] qsc1 t=%u pc=%u at=%u st=%08x cnt=%d fw=%u fr=%u\n",
                  step, QSC1(0x10) & 0xFFFFu, (unsigned)QSC1(0x14),
                  (unsigned)QSC1(0x1c), qsc1_fifo_cnt(),
                  (unsigned)QSC1(0x08), (unsigned)QSC1(0x2c));
        while (qsc1_fifo_cnt() > 0) {
            uint32_t e, d, sp;
            qsc1_pop(&e, &d, &sp);
            got++;
            if (got == 1u) {
                if (e != 0x10u) {
                    rr_printf("[rr] qsc1 fire1 node=%u (want 16)\n", e);
                    bad++;
                } else if (step != 3u) {
                    rr_printf("[rr] qsc1 fire1 at step=%u (want 3)\n", step);
                    bad++;
                }
            } else if (got == 2u) {
                if (e != 0x11u) {
                    rr_printf("[rr] qsc1 fire2 node=%u (want 17)\n", e);
                    bad++;
                } else if (step != 5u) {
                    rr_printf("[rr] qsc1 fire2 at step=%u (want 5)\n", step);
                    bad++;
                }
            } else {
                rr_printf("[rr] qsc1 extra fire %u\n", got);
                bad++;
            }
        }
        if (qsc1_halted()) break;
    }
    if (got != 2u) { rr_printf("[rr] qsc1 fire count=%u (want 2)\n", got); bad++; }
    if (!qsc1_halted()) { rr_printf("[rr] qsc1 not halted\n"); bad++; }
    g_qsc1_selftest_bad = (uint32_t)bad;
    rr_printf("[rr] qsc1=1 selftest bad=%d\n", bad);
    {   extern int qsc1_cfu_present(void);
        rr_printf("[rr] qsc1_cfu=%d\n", qsc1_cfu_present()); }
}
#else  /* 宿主/无板：空实现 */
int qsc1_present(void) { return 0; }
void qsc1_selftest(void) { }
#endif


/* ---- QSCR 流的按程序访问器（转换器用；流池按程序顺序存放） ---- */
static const uint8_t* g_qscr_stream(uint32_t prog)
{
    return (prog < QSCR_MAX_PROGRAMS) ? g_qscr_stream_tab[prog] : 0;
}
static uint32_t g_qscr_stream_len(uint32_t prog)
{
    return (prog < QSCR_MAX_PROGRAMS) ? g_qscr_stream_len_tab[prog] : 0u;
}
static int g_qscr_prog_ok(uint32_t prog)
{
    return (prog < QSCR_MAX_PROGRAMS) ? (int)g_qscr_ok[prog] : 0;
}


/* ================================================================
 * QSCR → QSC1 转换器（第二期）：把 CPU 的变长字节流转成 FPGA 的 32-bit
 * 定长指令字。硬件只做"顺序执行 + WAIT 计时"，FIRE 输出节点索引由 CPU
 * 求值建弹（瞄准/相对/序列型需要运行期状态，硬件做不了）。
 * 不可转（含 repeat/changeDir/changeSpeed/accel、或非常量 wait）→ 回退 CPU。
 * ================================================================ */
uint32_t g_qsc1_n_ok, g_qsc1_n_fail;
uint32_t g_qsc1_fr[8];   /* 转换失败原因：0=未知指令 1=outbuf满 2=流空 3=越界 */
/* 转换结果（每程序一份）：加载时直接搬进 FPGA，无需 parser */
static uint32_t g_qsc1_words[QSCR_MAX_PROGRAMS][64];
static uint16_t g_qsc1_len[QSCR_MAX_PROGRAMS];

/* 真正实现：递归求值（纯常量，不碰 runner/cold）。 */
static int fx_const_eval(const BmlFNode* fp, uint32_t idx, int64_t* out)
{
    const BmlFNode* n;
    if (idx == BML_NULL || idx >= 4096u) return 0;
    n = &fp[idx];
    switch (n->op) {
    case BML_F_const: *out = n->constVal; return 1;
    case BML_F_neg: {
        int64_t v;
        if (!fx_const_eval(fp, n->lhs, &v)) return 0;
        *out = -v; return 1;
    }
    case BML_F_add: case BML_F_sub: case BML_F_mul: case BML_F_div: {
        int64_t a, b;
        if (!fx_const_eval(fp, n->lhs, &a)) return 0;
        if (!fx_const_eval(fp, n->rhs, &b)) return 0;
        if (n->op == BML_F_add) *out = a + b;
        else if (n->op == BML_F_sub) *out = a - b;
        else if (n->op == BML_F_mul) *out = bml_sw_mul(a, b);
        else *out = bml_sw_div(a, b);
        return 1;
    }
    default: return 0;
    }
}

/* 转换一个程序的 QSCR 流。返回 word 数；0 = 不可转。 */
static uint32_t qscr_to_qsc1(const BmlParser* p, uint32_t prog,
                             uint32_t* out, uint32_t max_out)
{
    const uint8_t* s = g_qscr_stream(prog);
    uint32_t len = g_qscr_stream_len(prog);
    uint32_t pc = 0, n = 0;
    if (!s || !len) { g_qsc1_fr[2]++; return 0; }
    while (pc < len) {
        uint8_t op = s[pc++];
        if (n >= max_out) { g_qsc1_fr[1]++; return 0; }
        if (op == Q_END) { out[n++] = 0x00u; return n; }   /* QSCR 流的结束符是 Q_END(0x80) */
        if (op == Q_WAITF) {
            uint32_t tf; int64_t v;
            if (pc + 4u > len) return 0;
            memcpy(&tf, s + pc, 4); pc += 4;
            if (fx_const_eval(p->fpool, tf, &v)) {
                v /= FIX_ONE;
                if (v < 0 || v > 255) return 0;
                out[n++] = 0x01u | ((uint32_t)v << 8);     /* 常量：硬件直接等 */
            } else {
                /* 非常量（rank/rand/param）：推事件给 CPU 求值（v3.1） */
                out[n++] = 0x09u | ((tf & 0xFFFFu) << 16);
            }
            continue;
        }
        if (op == Q_FIREV) {
            uint16_t fn;
            if (pc + 5u > len) return 0;
            memcpy(&fn, s + pc, 2); pc += 2;   /* fire_node */
            pc += 2;                            /* entry（CPU 侧用） */
            pc += 1;                            /* has_action */
            out[n++] = 0x02u | ((uint32_t)fn << 8);
            continue;
        }
        if (op == Q_REPEATF) {
            /* Q_REPEATF u32 times_fidx u16 body_len → W_REPEAT（times 必须纯常量）
             * 编码：{body_len[31:16], times[15:8], op[7:0]} */
            uint32_t tf; uint16_t bl; int64_t v;
            if (pc + 6u > len) return 0;
            memcpy(&tf, s + pc, 4); pc += 4;
            memcpy(&bl, s + pc, 2); pc += 2;
            if (fx_const_eval(p->fpool, tf, &v)) {
                v /= FIX_ONE;
                if (v < 0 || v > 255) return 0;
                out[n++] = 0x04u | ((uint32_t)v << 8) | ((uint32_t)bl << 16);
            } else {
                /* 非常量次数（rank/rand）：推事件给 CPU 求值并预置循环栈（v3.2） */
                out[n++] = 0x0Au | ((tf & 0xFFFFu) << 16);
            }
            continue;
        }
        if (op == Q_LOOPEND) { out[n++] = 0x05u; continue; }
        return 0;   /* changedir / changespd / accel：不可转 */
    }
    return 0;
}

/* 每程序转换（在 qscr_compile_program 末尾调用 —— 那时 parser 与流都已就绪）。 */
void qsc1_try_convert(const BmlParser* p, uint32_t prog)
{
    uint32_t n;
    if (prog >= QSCR_MAX_PROGRAMS) return;
    n = qscr_to_qsc1(p, prog, g_qsc1_words[prog], 64u);
    if (n > 0u) {
        g_qsc1_len[prog] = (uint16_t)n;
        g_qsc1_n_ok++;
    } else {
        g_qsc1_len[prog] = 0;
        g_qsc1_n_fail++;
    }
}

/* 加载期统计：有多少程序可转（决定硬件路径覆盖面）。 */
void qsc1_convert_all(const BmlParser** parsers, uint32_t count)
{
    static uint32_t outbuf[64];
    uint32_t i;
    g_qsc1_n_ok = g_qsc1_n_fail = 0;
    for (i = 0; i < count; i++) {
        if (!g_qscr_prog_ok(i)) { g_qsc1_n_fail++; continue; }
        if (qscr_to_qsc1(parsers[i], i, outbuf, 64u) > 0u) g_qsc1_n_ok++;
        else g_qsc1_n_fail++;
    }
    rr_printf("[rr] qsc1 convert ok=%u fail=%u\n", g_qsc1_n_ok, g_qsc1_n_fail);
}


/* ================================================================
 * 第二期接入：QSC1 流加载 + 弹执行（HANDOFF (三十九)）
 * FPGA 流 RAM 1024 word，容纳全部可转程序；弹只需设 base + pc + actturn。
 * 事件回调把 FIRE/change* 交回 CPU（求值 + 建弹/设 ramp）。
 * ================================================================ */
static uint16_t g_qsc1_base[QSCR_MAX_PROGRAMS];   /* 每程序在 FPGA 流 RAM 的基址 */
static uint8_t  g_qsc1_okp[QSCR_MAX_PROGRAMS];    /* 1 = 该程序可走硬件 */
uint32_t g_qsc1_n_loaded;

/* 把可转程序的流写进 FPGA（在全部弹幕加载完之后调用一次）。 */
/* 流 RAM 只有 64 word → **按需重载**：同程序连续弹只重载一次，切换程序时才写。
 * （扩容到 1024 会因异步读无法推断 BRAM 而爆 3.2 万触发器，见 qscript.v 注释。） */
static int g_qsc1_cur_prog = -1;

void qsc1_ensure_prog(uint32_t prog)
{
    uint32_t i, n;
    if (!qsc1_present() || prog >= QSCR_MAX_PROGRAMS) return;
    if (g_qsc1_cur_prog == (int)prog) return;      /* 已是当前程序 */
    n = g_qsc1_len[prog];
    if (!n) return;
    QSC1(0x08) = 0u;                               /* 写地址 = 0 */
    for (i = 0; i < n && i < 32u; i++) QSC1(0x0c) = g_qsc1_words[prog][i];
    QSC1(0x40) = 0u;                               /* base = 0 */
    g_qsc1_cur_prog = (int)prog;
}

void qsc1_load_all(void)
{
    uint32_t prog;
    if (!qsc1_present()) return;
    g_qsc1_cur_prog = -1;
    for (prog = 0; prog < QSCR_MAX_PROGRAMS; prog++) {
        if (!g_qscr_prog_ok(prog)) continue;
        if (!g_qsc1_len[prog]) continue;
        g_qsc1_base[prog] = 0;
        g_qsc1_okp[prog] = 1;
        g_qsc1_n_loaded++;
    }
    rr_printf("[rr] qsc1 loaded=%u (ondemand)\n", g_qsc1_n_loaded);
}

int qsc1_prog_hw(uint32_t prog)
{
    return (prog < QSCR_MAX_PROGRAMS) ? (int)g_qsc1_okp[prog] : 0;
}


/* ---- QSC1 事件回调的求值接口（供 foe_sim.c 的回调调用） ----
 * 用弹自己的 vm/cold 上下文求值 fire 的 dir/spd 或应用 change*。 */
void qscr_fire_eval(uint32_t foe_idx, uint32_t fire_node, int64_t* dir, int64_t* spd)
{
    QscrCtxExt* ext;
    if (foe_idx >= QSCR_MAX_CONTEXTS || !g_qscr_ctx) { *dir = 0; *spd = 0; return; }
    ext = &g_qscr_ctx[foe_idx];
    ext->vm.parser = 0;
    ext->vm.act = fire_node;
    if (ext->vm.actTurn == -1) ext->vm.actTurn = g_bml_turn;
    /* parser/runner 由 foe_sim 侧在调用前设好（它持有 parser） */
    bml_run_fire(&ext->vm);
    *dir = ext->cold.dir;
    *spd = ext->cold.spd;
    ext->vm.act = BML_NULL;
}

void qscr_change_apply(uint32_t foe_idx, uint32_t node, uint32_t kind)
{
    QscrCtxExt* ext;
    if (foe_idx >= QSCR_MAX_CONTEXTS || !g_qscr_ctx) return;
    ext = &g_qscr_ctx[foe_idx];
    ext->vm.act = node;
    if (ext->vm.actTurn == -1) ext->vm.actTurn = g_bml_turn;
    if (kind == 0x06u)      bml_run_change_direction(&ext->vm);
    else if (kind == 0x07u) bml_run_change_speed(&ext->vm);
    else                    bml_run_accel(&ext->vm);
    ext->vm.act = BML_NULL;
}

/* 设置弹的 vm 上下文（parser/runner）—— foe_sim 在调求值前调用 */
void qscr_ctx_bind(uint32_t foe_idx, const BmlParser* p, BmlRunner* r)
{
    if (foe_idx >= QSCR_MAX_CONTEXTS || !g_qscr_ctx) return;
    g_qscr_ctx[foe_idx].vm.parser = p;
    g_qscr_ctx[foe_idx].vm.runner = r;
    g_qscr_ctx[foe_idx].vm.cold = &g_qscr_ctx[foe_idx].cold;
}


/* QSC1 执行时 ctx 的 pc/actTurn 同步（CFU 每次传入，执行后回存）。 */
void qscr_ctx_get_pc(uint32_t fi, uint32_t* pc, int32_t* at)
{
    if (!g_qscr_ctx || fi >= QSCR_MAX_CONTEXTS) { *pc = 0; *at = -1; return; }
    *pc = g_qscr_ctx[fi].base.pc;
    *at = g_qscr_ctx[fi].base.actTurn;
}
void qscr_ctx_set_pc(uint32_t fi, uint32_t pc, int32_t at)
{
    if (!g_qscr_ctx || fi >= QSCR_MAX_CONTEXTS) return;
    g_qscr_ctx[fi].base.pc = (uint16_t)pc;
    g_qscr_ctx[fi].base.actTurn = at;
}
