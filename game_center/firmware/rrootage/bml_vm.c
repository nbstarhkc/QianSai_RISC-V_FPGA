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

#ifdef RR_WIDE_PROF
extern uint32_t g_p_lin, g_p_num, g_p_impl, g_p_ref, g_p_spd, g_p_dir, g_p_fmul, g_p_fdiv;
#define PCNT(x) do { g_p_##x++; } while (0)
#else
#define PCNT(x) do { } while (0)
#endif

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

fix_t bml_f_mul(fix_t a, fix_t b)
{
    if (a == FIX_ONE) return b;
    if (b == FIX_ONE) return a;
    if (a == 0 || b == 0) return 0;
    PCNT(fmul);
#ifdef RR_BOARD
    qmth_selftest();
    if (rr_qmth_present()) return (fix_t)rr_qmth_op(a, b, 1);
#endif
    return bml_sw_mul(a, b);
}

fix_t bml_f_div(fix_t a, fix_t b)
{
    if (b == 0) return 0;
    PCNT(fdiv);
#ifdef RR_BOARD
    if (rr_qmth_present()) return (fix_t)rr_qmth_op(a, b, 2);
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

/* Fixed child operands, opt-in only. Reuse the blob's reserved node word:
 * bit15 valid, four 3-bit child-list positions (7 = absent). This costs no
 * pool, parser pointer or per-instance bytes and reparse always rebuilds it.
 * A node with >7 children falls back wholesale. The blob is already writable
 * (constant folding and shared parent mutation require that independently).
 * Slot meanings depend ONLY on node name; first matching child wins exactly
 * as in bml_get_child. Do not cache traversal/parent or evaluated formulas. */
#ifdef RR_BML_OPERAND_INDEX
static int bml_operand_slot(int kind, int name)
{
    switch (kind) {
    case BML_N_fire:
        if (name == BML_N_speed) return 0;
        if (name == BML_N_direction) return 1;
        if (name == BML_N_bullet) return 2;
        if (name == BML_N_bulletRef) return 3;
        break;
    case BML_N_bullet:
        if (name == BML_N_speed) return 0;
        if (name == BML_N_direction) return 1;
        if (name == BML_N_action) return 2;
        if (name == BML_N_actionRef) return 3;
        break;
    case BML_N_repeat:
        if (name == BML_N_times) return 0;
        if (name == BML_N_action) return 1;
        if (name == BML_N_actionRef) return 2;
        break;
    case BML_N_changeSpeed:
        if (name == BML_N_term) return 0;
        if (name == BML_N_speed) return 1;
        break;
    }
    return -1;
}

static void bml_index_operands(BmlParser* p)
{
    uint32_t i, k;
    for (i = 0; i < p->hdr->nodeCount; i++) {
        BmlNode* n = (BmlNode*)(uintptr_t)&p->nodes[i];
        uint16_t word = 0x8fffu;
        n->_r0 = 0;                    /* no stale word survives reparse */
        if (n->childCount > 7 ||
            (n->name != BML_N_fire && n->name != BML_N_bullet &&
             n->name != BML_N_repeat && n->name != BML_N_changeSpeed)) continue;
        if (n->firstChild > p->hdr->childrenTotal ||
            n->childCount > p->hdr->childrenTotal - n->firstChild) continue;
        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            int slot;
            if (c >= p->hdr->nodeCount) break;
            slot = bml_operand_slot(n->name, p->nodes[c].name);
            if (slot >= 0 && ((word >> (slot * 3)) & 7u) == 7u)
                word = (uint16_t)((word & ~(7u << (slot * 3))) | (k << (slot * 3)));
        }
        if (k == n->childCount) n->_r0 = word;
    }
}
#endif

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
#ifdef RR_BML_OPERAND_INDEX
    bml_index_operands(p);
#endif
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
#if defined(RR_BML_OPERAND_INDEX) && !defined(RR_BML_INDEX_BASELINE)
    if (n->_r0 & 0x8000u) {
        int slot = bml_operand_slot(n->name, name);
        if (slot >= 0) {
            k = (n->_r0 >> (slot * 3)) & 7u;
            return k == 7u ? BML_NULL : p->children[n->firstChild + k];
        }
    }
#endif
    for (k = 0; k < n->childCount; k++) {
        uint32_t c = p->children[n->firstChild + k];
        if (p->nodes[c].name == (uint16_t)name) return c;
    }
    return BML_NULL;
}

uint32_t bml_next(const BmlParser* p, uint32_t node)
{
    if (p->next_sib && node < BML_NEXT_CAP) return p->next_sib[node];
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
    if (idx == BML_NULL) return 0;
    n = &im->parser->fpool[idx];
    switch (n->op) {
    case BML_F_const: return n->constVal;
    case BML_F_rand:  return im->runner->get_rand(im->runner);
    case BML_F_rank:  return im->runner->get_rank(im->runner);
    case BML_F_param:
        if ((int)n->paramId < im->cold->nparams) return im->cold->params[n->paramId];
        return FIX_ONE;                       /* Param::value() 的 default 1 */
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
    PCNT(num);
    uint32_t f = im->parser->nodes[node].formulaRoot;
    if (f == BML_NO_FORMULA) return 0;
    return fx_eval(im, f);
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
    if (dx == 0) {                          /* lin_get 在 dx==0 时直接返回 lastY */
        bml_grad_t z;
        z.lo = 0; z.hi = 0;
        return z;
    }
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
    /* 板端：128 位整数 Q16.112，与 PC 的 __int128 逐位一致（不再用 double）。 */
    {
        int64_t dy = lastY - firstY;
        int neg = ((dy < 0) != (dx < 0));
        uint64_t uy = (uint64_t)(dy < 0 ? -dy : dy);
        uint64_t udx = (uint64_t)(dx < 0 ? -dx : dx);
        rr_u128v n, q;
        bml_grad_t g;
        n.lo = 0; n.hi = uy;
        q = rr_u128_div64_v(n, udx);
        if (neg) {
            g.lo = ~q.lo + 1u;
            g.hi = (int64_t)(~q.hi + (g.lo == 0 ? 1u : 0u));
        } else {
            g.lo = q.lo; g.hi = (int64_t)q.hi;
        }
        return g;
    }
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
    /* (g*t + 2^63) >> 64，全整数；g 的 128 位乘 t 后再取高 64 位。 */
    {
        int64_t xd = (int64_t)(x - firstX);
        int neg = ((g.hi < 0) != (xd < 0));
        uint64_t gl, gh, ux, vlo;
        rr_u128v p_lo, p_hi, w;
        if (g.hi < 0) {
            gl = ~g.lo + 1u;
            gh = (uint64_t)(~g.hi + (gl == 0 ? 1u : 0u));
        } else {
            gl = g.lo; gh = (uint64_t)g.hi;
        }
        ux = (uint64_t)(xd < 0 ? -xd : xd);
        p_lo = rr_u128_mul(gl, ux);
        p_hi = rr_u128_mul(gh, ux);
        w.lo = p_hi.lo + p_lo.hi;
        w.hi = p_hi.hi + ((w.lo < p_lo.hi) ? 1u : 0u);
        (void)vlo;
        if (neg) {                          /* 128-bit two's complement */
            w.lo = ~w.lo + 1u;
            w.hi = (uint64_t)(~(int64_t)w.hi + (w.lo == 0 ? 1u : 0u));
        }
        /* signed (w + 2^63) >> 64: add first, then take the high word */
        w.lo += 0x8000000000000000ULL;
        if (w.lo < 0x8000000000000000ULL) w.hi += 1u;
        v = (fix_t)(int64_t)w.hi;
    }
#else
    v = (fix_t)((g * (x - firstX) + ((rr_wide)1 << 63)) >> 64);
#endif
    return firstY + v;
}

/* ---------------------------------------------------------------- changes() */
static void bml_changes(BmlImpl* im)
{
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
            im->cold->cd.lastY = dirFirst + (fix_t)(dir * (fix_t)term);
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
        spd = (fix_t)(bml_number(im, spdNode) * (fix_t)term)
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
            if (typ == BML_T_sequence) finalSpd = firstSpd + (fix_t)(val * (fix_t)term);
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
            if (typ == BML_T_sequence) finalSpd = firstSpd + (fix_t)(val * (fix_t)term);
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
            if (typ == BML_T_sequence) finalSpd = firstSpd + (fix_t)(val * (fix_t)term);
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
            if (typ == BML_T_sequence) finalSpd = firstSpd + (fix_t)(val * (fix_t)term);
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
    switch (im->parser->nodes[im->act].name) {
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
}

static int bml_is_turn_end(BmlImpl* im)
{
    return bml_impl_is_end(im) || im->actTurn > im->endTurn;
}

/* runSub() */
static void bml_run_sub(BmlImpl* im)
{
    while (im->act != BML_NULL && !bml_is_turn_end(im)) {
        uint32_t prev = im->act;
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
}

int bml_impl_is_end(const BmlImpl* im) { return im->end; }

void bml_impl_run(BmlImpl* im)
{
    PCNT(impl);
    if (im->parser == NULL || im->end) return;
    /* Idle/wait path: most live bullets sit here every tick. */
    if (im->act == BML_NULL) {
        im->endTurn = g_bml_turn;
        if (im->has_changeDir | im->has_changeSpeed | im->has_accelx | im->has_accely) {
            bml_changes(im);
        } else if (im->actTurn <= g_bml_turn) {
            im->end = 1;
        }
        return;
    }
    if (im->act >= im->parser->hdr->nodeCount) { im->end = 1; return; }

    bml_changes(im);
    im->endTurn = g_bml_turn;

    im->act = im->node[im->actIte];
    if (im->actTurn == -1) im->actTurn = g_bml_turn;

    bml_run_sub(im);

    if (im->act == BML_NULL) {
        im->actIte++;
        if (im->actIte != im->node_count) im->act = im->node[im->actIte];
    } else {
        im->node[im->actIte] = im->act;
    }
}
