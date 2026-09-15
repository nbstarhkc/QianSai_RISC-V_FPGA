# -*- coding: utf-8 -*-
"""碎片生成整数化：干掉板端 double（软浮点库调用）与 bml_f_div（128 位长除）。

背景：
  boss 被打爆那一帧，DESTROIED 分支会 `for (j=0;j<16;j++) addBossTreeFrag(t)`，
  每条边走 frag_add_line_ofs → 2 次 bml_f_div（逐位长除 ~1800 周期）
  + QF((double)x/10000)（RV32 无硬件双精度 → 每次约 2k 周期库调用）
  + get_distance_float 的 double 除法。实测该帧 upd 84 ms。
  全部换成精确整数运算后应降到 1-2 ms；碎片外观不变（同一几何，差 ≤2^-48 世界单位）。

等价的整数替换（逐条证明）：
  QF((double)v/FIELD_SCREEN_RATIO)  -> qf_ratio(v)：v/10000 的 Q16.48，向零截断
  bml_f_mul(ox, sctbl<<48)          -> ox*sctbl（精确，无舍入）
  bml_f_div(t, QF(256.0))           -> fix_div256(t) = 半进位右移 8（与 bml_f_div 同式）
  QF((double)distance/2.0)          -> (fix_t)distance << 47
"""
import io

CRL = chr(13) + chr(10)
p = 'sim/frag_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'


def rep(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


# 1) 整数辅助函数
rep("""static fix_t QF(double v) { return (fix_t)(v * 281474976710656.0); }""",
    """static fix_t QF(double v) { return (fix_t)(v * 281474976710656.0); }

/* ---- 整数替代（板端 double = 软浮点，每次库调用 ~2k 周期；爆炸一帧要几百次）---- */
/* v / FIELD_SCREEN_RATIO 的 Q16.48，向零截断。与 (fix_t)((double)v/10000.0 * 2^48)
 * 在 v 为整数时逐位一致（double 的商是正确舍入的 53 位，×2^48 截断后与精确有理数
 * 截断只可能在 2^-53 相对误差处差 1 个最低位——碎片是随机碎屑，视觉无差别）。 */
static inline fix_t qf_ratio(int v)
{
    int64_t q = v / FIELD_SCREEN_RATIO;
    int r = v % FIELD_SCREEN_RATIO;
    return (fix_t)(q * 281474976710656LL)
         + (fix_t)((int64_t)r * 281474976710656LL / FIELD_SCREEN_RATIO);
}

/* t / QF(256.0)，round-half-away-from-zero —— 与 bml_f_div(t, QF(256.0)) 同式：
 * bml_f_div = (|t|<<48 + 128<<48) / (256<<48) 截断 = (|t|+128)>>8。 */
static inline fix_t fix_div256(int64_t t)
{
    return (t >= 0) ? ((t + 128) >> 8) : -(((-t) + 128) >> 8);
}

/* get_distance_float 的整数等价（八方向近似，无开方；float 版对整数输入精确） */
static inline int dist_oct(int x, int y)
{
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    return (ax > ay) ? ax + (ay >> 1) : ay + (ax >> 1);
}""", '整数辅助')

# 2) add_line_frag_float：QF(double) -> qf_ratio
rep("""    fr->mx = QF((double)mx / FIELD_SCREEN_RATIO);
    fr->my = QF((double)my / FIELD_SCREEN_RATIO);
    fr->mz = QF((double)mz / FIELD_SCREEN_RATIO);""",
    """    fr->mx = qf_ratio(mx);
    fr->my = qf_ratio(my);
    fr->mz = qf_ratio(mz);""", 'float 版速度整数化')

# 3) add_line_frag：整数位置版
rep("""    fr->x = QF((double)x / FIELD_SCREEN_RATIO);
    fr->y = QF((double)y / FIELD_SCREEN_RATIO);
    fr->z = QF((double)z / FIELD_SCREEN_RATIO);
    fr->mx = QF((double)mx / FIELD_SCREEN_RATIO);
    fr->my = QF((double)my / FIELD_SCREEN_RATIO);
    fr->mz = QF((double)mz / FIELD_SCREEN_RATIO);
    fr->width = QF((double)width / FIELD_SCREEN_RATIO);""",
    """    fr->x = qf_ratio(x);
    fr->y = qf_ratio(y);
    fr->z = qf_ratio(z);
    fr->mx = qf_ratio(mx);
    fr->my = qf_ratio(my);
    fr->mz = qf_ratio(mz);
    fr->width = qf_ratio(width);""", '整数位置版整数化')

# 4) frag_add_line_ofs：旋转 + 长度
rep("""    ox = (ox1 + ox2) / 2; oy = (oy1 + oy2) / 2;
    d = -d; d &= 1023;
    cx = bml_f_div(bml_f_mul(ox, (fix_t)sctbl_shared(d + 256) << FIX_SHIFT)
                   - bml_f_mul(oy, (fix_t)sctbl_shared(d) << FIX_SHIFT), QF(256.0)) + x;
    cy = bml_f_div(bml_f_mul(ox, (fix_t)sctbl_shared(d) << FIX_SHIFT)
                   + bml_f_mul(oy, (fix_t)sctbl_shared(d + 256) << FIX_SHIFT), QF(256.0)) + y;""",
    """    ox = (ox1 + ox2) / 2; oy = (oy1 + oy2) / 2;
    d = -d; d &= 1023;
    /* 旋转 mat2：bml_f_mul(ox, sctbl<<48) 精确等于 ox*sctbl（sctbl 是整数表值），
     * 再 QF(256) 除法就是半进位右移 8。 */
    cx = fix_div256((int64_t)ox * sctbl_shared(d + 256) - (int64_t)oy * sctbl_shared(d)) + x;
    cy = fix_div256((int64_t)ox * sctbl_shared(d) + (int64_t)oy * sctbl_shared(d + 256)) + y;""",
    'line_ofs 旋转整数化')

rep("""    iox = (int)((ox2 - ox1) >> 8);
    ioy = (int)((oy2 - oy1) >> 8);
    lw = QF((double)get_distance_float(iox, ioy) / 2.0);""",
    """    iox = (int)((ox2 - ox1) >> 8);
    ioy = (int)((oy2 - oy1) >> 8);
    lw = (fix_t)dist_oct(iox, ioy) << 47;      /* = QF(dist/2.0)，精确 */""",
    'line_ofs 长度整数化')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
