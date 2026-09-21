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
extern uint32_t g_p_lin, g_p_num, g_p_impl, g_p_ref, g_p_spd, g_p_dir;
#define PCNT(x) do { g_p_##x++; } while (0)
#else
#define PCNT(x) do { } while (0)
#endif

#include <string.h>

/* ---------------------------------------------------------------- 数值 */
/* 乘除都做 round-half-away-from-zero。为什么不是截断：原版是 double 的
 * round-to-nearest，某些"除不尽"的组合会被舍入恰好拉回整数（如
 * 0.5/60 的 double 略小于 1/120，但 ×15 后双精度舍入恰好得到 0.125，
 * 于是 (int)(0.125*512)=64）。截断会丢掉这个"拉回"，实测就是
 * side_cracker/aim_accel_90deg 这类 1 单位偏差。 */
fix_t bml_f_mul(fix_t a, fix_t b)
{
#ifdef RR_BOARD
    return (fix_t)rr_fix_mul(a, b);          /* 精确整数实现（RV32 无 rr_wide） */
#else
    rr_wide v = (rr_wide)a * (rr_wide)b;
    if (v >= 0) return (fix_t)((v + (FIX_ONE >> 1)) / FIX_ONE);
    return (fix_t)(-(((-v) + (FIX_ONE >> 1)) / FIX_ONE));
#endif
}

fix_t bml_f_div(fix_t a, fix_t b)
{
#ifdef RR_BOARD
    return (fix_t)rr_fix_div(a, b);
#else
    rr_wide n;
    int neg;
    rr_uwide an, ab, q;
    if (b == 0) return 0;                 /* 原版是 double inf/nan；这里退化为 0 */
    n = (rr_wide)a * FIX_ONE;
    neg = ((n < 0) != (b < 0));
    an = (rr_uwide)(n < 0 ? -n : n);
    ab = (rr_uwide)(b < 0 ? -b : b);
    q = (an + ab / 2) / ab;
    return (fix_t)(neg ? -(int64_t)q : (int64_t)q);
#endif
}

fix_t bml_f_abs(fix_t a) { return a < 0 ? -a : a; }

int bml_f_to_int(fix_t a) { return (int)(a / FIX_ONE); }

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
        if ((int)n->paramId < im->nparams) return im->params[n->paramId];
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
static fix_t lin_get(int firstX, int lastX, fix_t firstY, fix_t lastY, int x)
{
    PCNT(lin);
    int dx = lastX - firstX;
    rr_wide g;
    fix_t v;
    if (dx == 0) return lastY;              /* 原版 gradient 为 inf/nan；退化 */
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
    g = (rr_wide)(lastY - firstY) * 18446744073709551616.0 / (rr_wide)dx;
    v = (fix_t)((g * (rr_wide)(x - firstX) + 9223372036854775808.0) / 18446744073709551616.0);
#else
    g = ((rr_wide)(lastY - firstY) << 64) / dx;
    v = (fix_t)((g * (x - firstX) + ((rr_wide)1 << 63)) >> 64);
#endif
    return firstY + v;
}

/* ---------------------------------------------------------------- changes() */
static void bml_changes(BmlImpl* im)
{
    BmlRunner* r = im->runner;
    int now = r->get_turn(r);

    if (im->has_changeDir) {
        if (now >= im->cd_lastX) {
            r->do_change_direction(r, im->cd_lastY);
            im->has_changeDir = 0;
        } else {
            r->do_change_direction(r, lin_get(im->cd_firstX, im->cd_lastX,
                                              im->cd_firstY, im->cd_lastY, now));
        }
    }
    if (im->has_changeSpeed) {
        if (now >= im->cs_lastX) {
            r->do_change_speed(r, im->cs_lastY);
            im->has_changeSpeed = 0;
        } else {
            r->do_change_speed(r, lin_get(im->cs_firstX, im->cs_lastX,
                                          im->cs_firstY, im->cs_lastY, now));
        }
    }
    if (im->has_accelx) {
        if (now >= im->ax_lastX) {
            r->do_accel_x(r, im->ax_lastY);
            im->has_accelx = 0;
        } else {
            r->do_accel_x(r, lin_get(im->ax_firstX, im->ax_lastX,
                                     im->ax_firstY, im->ax_lastY, now));
        }
    }
    if (im->has_accely) {
        if (now >= im->ay_lastX) {
            r->do_accel_y(r, im->ay_lastY);
            im->has_accely = 0;
        } else {
            r->do_accel_y(r, lin_get(im->ay_firstX, im->ay_lastX,
                                     im->ay_firstY, im->ay_lastY, now));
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
            if (!im->prevDir_valid) {
                dir = 0;
                isDefault = 1;
            } else {
                dir += im->prevDir;
            }
        } else {
            isDefault = 1;                    /* aim */
        }
    }
    if (isDefault) dir += r->get_aim_direction(r);

    while (dir > 360 * FIX_ONE) dir -= 360 * FIX_ONE;
    while (dir < 0) dir += 360 * FIX_ONE;

    if (prevChange) {
        im->prevDir = dir;
        im->prevDir_valid = 1;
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
            if (!im->prevSpd_valid) spd = FIX_ONE;
            else spd += im->prevSpd;
        }
    }
    im->prevSpd = spd;
    im->prevSpd_valid = 1;
    return spd;
}

static void bml_set_speed(BmlImpl* im)
{
    uint32_t s = bml_get_child(im->parser, im->act, BML_N_speed);
    if (s == BML_NULL) return;
    im->spd = bml_get_speed(im, s);
    im->spd_valid = 1;
}

static void bml_set_direction(BmlImpl* im)
{
    uint32_t d = bml_get_child(im->parser, im->act, BML_N_direction);
    if (d == BML_NULL) return;
    im->dir = bml_get_direction(im, d, 1);
    im->dir_valid = 1;
}

/* ---------------------------------------------------------------- 命令 */
static void bml_run_bullet(BmlImpl* im)
{
    const BmlParser* p = im->parser;
    bml_set_speed(im);
    bml_set_direction(im);
    if (!im->spd_valid) {
        im->spd = im->runner->get_default_speed(im->runner);
        im->spd_valid = 1;
        im->prevSpd = im->spd;
        im->prevSpd_valid = 1;
    }
    if (!im->dir_valid) {
        im->dir = im->runner->get_aim_direction(im->runner);
        im->dir_valid = 1;
        im->prevDir = im->dir;
        im->prevDir_valid = 1;
    }

    if (bml_get_child(p, im->act, BML_N_action) == BML_NULL &&
        bml_get_child(p, im->act, BML_N_actionRef) == BML_NULL) {
        im->runner->create_simple_bullet(im->runner, im->dir, im->spd);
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
        st.nparams = im->nparams;
        memcpy(st.params, im->params, sizeof(fix_t) * BML_MAX_PARAMS);
        im->runner->create_bullet(im->runner, &st, im->dir, im->spd);
    }
    im->act = BML_NULL;
}

static void bml_run_fire(BmlImpl* im)
{
    const BmlParser* p = im->parser;
    uint32_t b;
    im->spd_valid = 0;                                   /* shotInit() */
    im->dir_valid = 0;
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
    if (im->repeatTop >= BML_MAX_STACK) { im->act = BML_NULL; return; }
    rep = &im->repeatStack[im->repeatTop++];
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

    if (im->refTop >= BML_MAX_STACK) { im->act = BML_NULL; return; }
    e = &im->refStack[im->refTop++];
    e->node = refnode;
    e->nparams = im->nparams;
    memcpy(e->params, im->params, sizeof(fix_t) * BML_MAX_PARAMS);

    memcpy(im->params, newparams, sizeof(fix_t) * BML_MAX_PARAMS);
    im->nparams = nn;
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
            im->cd_firstX = im->actTurn; im->cd_lastX = finalTurn;
            im->cd_firstY = dirFirst;    im->cd_lastY = dirFirst + (fix_t)((rr_wide)dir * term);
        } else {
            fix_t sp1 = dir - dirFirst;
            fix_t sp2 = (sp1 > 0) ? sp1 - 360 * FIX_ONE : sp1 + 360 * FIX_ONE;
            fix_t sp = (bml_f_abs(sp1) < bml_f_abs(sp2)) ? sp1 : sp2;
            im->cd_firstX = im->actTurn; im->cd_lastX = finalTurn;
            im->cd_firstY = dirFirst;    im->cd_lastY = dirFirst + sp;
        }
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
    im->cs_firstX = im->actTurn;
    im->cs_lastX = im->actTurn + term;
    im->cs_firstY = im->runner->get_bullet_speed(im->runner);
    im->cs_lastY = spd;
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
            im->ax_firstX = im->actTurn; im->ax_lastX = finalTurn;
            im->ax_firstY = firstSpd;    im->ax_lastY = finalSpd;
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
            im->ay_firstX = im->actTurn; im->ay_lastX = finalTurn;
            im->ay_firstY = firstSpd;    im->ay_lastY = finalSpd;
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
            im->ax_firstX = im->actTurn; im->ax_lastX = finalTurn;
            im->ax_firstY = firstSpd;    im->ax_lastY = finalSpd;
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
            im->ay_firstX = im->actTurn; im->ay_lastX = finalTurn;
            im->ay_firstY = firstSpd;    im->ay_lastY = finalSpd;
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
                im->refTop--;
                prev = im->refStack[im->refTop].node;
                im->nparams = im->refStack[im->refTop].nparams;
                memcpy(im->params, im->refStack[im->refTop].params,
                       sizeof(fix_t) * BML_MAX_PARAMS);
            }
        }
        if (im->act == BML_NULL) im->act = bml_next(im->parser, prev);

        while (im->act == BML_NULL) {
            uint32_t par = im->parser->nodes[prev].parent;
            if (par != BML_NULL && im->parser->nodes[par].name == BML_N_repeat) {
                BmlRepeat* rep = &im->repeatStack[im->repeatTop - 1];
                rep->ite++;
                if (rep->ite < rep->end) {
                    im->act = rep->act;
                    break;
                } else {
                    im->repeatTop--;
                }
            }
            im->act = par;
            if (im->act == BML_NULL) break;
            prev = im->act;

            {
                uint32_t pp = im->parser->nodes[prev].parent;
                if (pp != BML_NULL &&
                    im->parser->nodes[pp].name == BML_N_bulletml) {
                    im->refTop--;
                    prev = im->act = im->refStack[im->refTop].node;
                    im->nparams = im->refStack[im->refTop].nparams;
                    memcpy(im->params, im->refStack[im->refTop].params,
                           sizeof(fix_t) * BML_MAX_PARAMS);
                }
            }
            im->act = bml_next(im->parser, im->act);
        }
    }
}

void bml_impl_init(BmlImpl* im, const BmlParser* p, BmlRunner* r,
                   const BmlState* st)
{
    int i;
    memset(im, 0, sizeof(*im));
    im->parser = p;
    im->runner = r;
    im->node_count = st->node_count;
    for (i = 0; i < st->node_count && i < BML_MAX_ACTIONS; i++)
        im->node[i] = st->nodes[i];
    im->nparams = st->nparams;
    memcpy(im->params, st->params, sizeof(fix_t) * BML_MAX_PARAMS);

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
    if (im->parser == NULL) return;          /* 未初始化的 impl（防御） */
    if (im->act != BML_NULL && im->act >= im->parser->hdr->nodeCount) {
        im->end = 1;                         /* 脏 act：结束这个 impl 而不是崩 */
        return;
    }
    if (bml_impl_is_end(im)) return;

    bml_changes(im);
    im->endTurn = im->runner->get_turn(im->runner);

    /* 等待最后的 wait / change 系 */
    if (im->act == BML_NULL) {
        if (!bml_is_turn_end(im)) {
            if (!im->has_changeDir && !im->has_changeSpeed &&
                !im->has_accelx && !im->has_accely) {
                im->end = 1;
            }
        }
        return;
    }

    im->act = im->node[im->actIte];
    if (im->actTurn == -1) im->actTurn = im->runner->get_turn(im->runner);

    bml_run_sub(im);

    if (im->act == BML_NULL) {
        im->actIte++;
        if (im->actIte != im->node_count) im->act = im->node[im->actIte];
    } else {
        im->node[im->actIte] = im->act;
    }
}
