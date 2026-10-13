
/* ================================================================
 * 重放轨迹记录（事件时间线地基，2026-09-26 (二十四)）
 * 每次 create 记录 (逻辑步序, x, y, dir, spd) 的 FNV 流式哈希；
 * rr_bench_start 把上一轮哈希存 prev，两轮 det 调度下逐位一致 =
 * 弹幕轨迹可确定性重放 —— 事件时间线（预展开查表建弹）的前提。
 * ================================================================ */
uint64_t g_replay_hash;
uint32_t g_replay_n;
static void rr_replay_rec(int32_t x, int32_t y, int64_t d, int64_t sp)
{
    uint32_t w[6];
    int i;
    w[0] = (uint32_t)g_bml_turn;
    w[1] = (uint32_t)x; w[2] = (uint32_t)y;
    w[3] = (uint32_t)d; w[4] = (uint32_t)sp;
    w[5] = 0u;
    for (i = 0; i < 6; i++)
        g_replay_hash = (g_replay_hash ^ w[i]) * 1099511628211ULL;
    g_replay_n++;
}
void rr_replay_reset(void) { g_replay_hash = 1469598103934665603ULL; g_replay_n = 0; }

/* ================================================================
 * QSCR 编译器 v1（bml_qscr.h）—— 弹幕脚本 -> 顺序指令流
 * 覆盖：action/fire/wait/repeat(常量 times 展开)/actionRef/bulletRef/
 *       fireRef(内联)/vanish。changeDir/changeSpeed/accel、fire 的
 *       direction/speed 非常量公式、wait 变速：整程序回退旧解释器。
 * ================================================================ */
static uint8_t  g_qscr_pool[24576] __attribute__((aligned(8)));
static uint32_t g_qscr_used;
static uint32_t g_qscr_entry[QSCR_MAX_PROGRAMS];
static uint8_t  g_qscr_ok[QSCR_MAX_PROGRAMS];
uint32_t g_qscr_n_ok, g_qscr_n_fail, g_qscr_n_nodes;

static int qscr_eval_const(const BmlFNode* fp, uint32_t idx, int64_t* out)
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
        int64_t dir_v = 0, spd_v = 0;
        uint32_t e, k2;
        if (w + 24 > end) return 0;
        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction) {
                if (cn->type != BML_T_none && cn->type != BML_T_absolute) return 0;
                dir_f = cn->formulaRoot;
            } else if (cn->name == BML_N_speed) {
                if (cn->type != BML_T_none && cn->type != BML_T_absolute) return 0;
                spd_f = cn->formulaRoot;
            } else if (cn->name == BML_N_bullet || cn->name == BML_N_bulletRef) {
                bnode = c;
            }
        }
        if (bnode == BML_NULL) return 0;
        if (dir_f != BML_NULL && !qscr_eval_const(p->fpool, dir_f, &dir_v)) return 0;
        if (spd_f != BML_NULL && !qscr_eval_const(p->fpool, spd_f, &spd_v)) return 0;
        bn = &p->nodes[bnode];
        if (bn->name == BML_N_bulletRef) {
            uint32_t bt = p->bulletRef[bn->refID];
            if (bt == BML_NULL || bt >= p->hdr->nodeCount) return 0;
            bn = &p->nodes[bt];
        }
        e = (uint32_t)(w - g_qscr_pool);
        for (k2 = 0; k2 < bn->childCount; k2++) {
            uint32_t c2 = p->children[bn->firstChild + k2];
            const BmlNode* cn2 = &p->nodes[c2];
            uint32_t tgt;
            if (cn2->name != BML_N_action && cn2->name != BML_N_actionRef) continue;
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
        *w++ = Q_FIRE;
        {   uint16_t ee = (uint16_t)e;
            memcpy(w, &ee, 2); w += 2;
            memcpy(w, &dir_v, 8); w += 8;
            memcpy(w, &spd_v, 8); w += 8;
        }
        return w;
    }
    case BML_N_wait: {
        int64_t v = 0;
        uint32_t k2, have_term = 0;
        if (w + 4 > end) return 0;
        for (k2 = 0; k2 < n->childCount; k2++) {
            uint32_t c = p->children[n->firstChild + k2];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_direction || cn->name == BML_N_speed)
                return 0;
            if (cn->name == BML_N_term) {
                if (cn->formulaRoot == BML_NULL) return 0;
                if (!qscr_eval_const(p->fpool, cn->formulaRoot, &v)) return 0;
                have_term = 1;
            }
        }
        if (!have_term) return 0;
        v /= FIX_ONE;
        if (v < 0) v = 0;
        if (v > 65535) v = 65535;
        *w++ = Q_WAIT16;
        {   uint16_t nn = (uint16_t)v;
            memcpy(w, &nn, 2); w += 2;
        }
        return w;
    }
    case BML_N_repeat: {
        uint32_t times_node = BML_NULL, act_node = BML_NULL, t;
        int64_t times_v = 0;
        for (k = 0; k < n->childCount; k++) {
            uint32_t c = p->children[n->firstChild + k];
            const BmlNode* cn = &p->nodes[c];
            if (cn->name == BML_N_times) times_node = c;
            else if (cn->name == BML_N_action || cn->name == BML_N_actionRef)
                act_node = c;
        }
        if (act_node == BML_NULL || times_node == BML_NULL) return 0;
        {   const BmlNode* tn = &p->nodes[times_node];
            if (tn->formulaRoot == BML_NULL) return 0;
            if (!qscr_eval_const(p->fpool, tn->formulaRoot, &times_v)) return 0;
        }
        times_v /= FIX_ONE;
        if (times_v < 0 || times_v > 4096) return 0;
        if (p->nodes[act_node].name == BML_N_actionRef) {
            act_node = p->actionRef[p->nodes[act_node].refID];
            if (act_node == BML_NULL || act_node >= p->hdr->nodeCount) return 0;
        }
        for (t = 0; t < (uint32_t)times_v; t++) {
            uint8_t* w2 = qscr_compile_node(p, act_node, w, end, entry_out);
            if (!w2) return 0;
            w = w2;
        }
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
    default:
        return 0;
    }
}

int qscr_compile_program(const BmlParser* p, uint32_t prog)
{
    uint8_t* w = g_qscr_pool + g_qscr_used;
    uint8_t* end = g_qscr_pool + sizeof(g_qscr_pool);
    uint32_t entry_out = 0;
    const BmlNode* tn;
    if (p->hdr->topCount != 1) { g_qscr_n_fail++; return 0; }
    tn = &p->nodes[p->topActions[0]];
    if (tn->name != BML_N_action) { g_qscr_n_fail++; return 0; }
    w = qscr_compile_node(p, p->topActions[0], w, end, &entry_out);
    if (!w) { g_qscr_n_fail++; return 0; }
    *w++ = Q_END;
    g_qscr_entry[prog] = entry_out;
    g_qscr_ok[prog] = 1;
    g_qscr_used = (uint32_t)(w - g_qscr_pool);
    g_qscr_n_ok++;
    return 1;
}
