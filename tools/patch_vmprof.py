# -*- coding: utf-8 -*-
"""给弹幕 VM 的热点函数加调用计数（-DRR_WIDE_PROF 时编入，板端每帧打印）：
   lin_get(序列插值) / bml_number(公式求值) / bml_impl_run(指令) / bml_run_ref
先看清 foe 那几毫秒到底花在谁身上，再决定改哪。
"""
import io

BS = chr(92)
LF = '\n'
p = 'sim/bml_vm.c'
s = io.open(p, encoding='utf-8', newline='').read()


def rep(old, new, label):
    global s
    o, n = old.replace('\n', LF), new.replace('\n', LF)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


# 计数器（板端只在这些函数入口 ++，PC 端不编）
rep("""#include "rr_wide.h\"""",
    """#include "rr_wide.h"

#ifdef RR_WIDE_PROF
uint32_t g_p_lin, g_p_num, g_p_impl, g_p_ref, g_p_spd, g_p_dir;
#define PCNT(x) do { g_p_##x++; } while (0)
#else
#define PCNT(x) do { } while (0)
#endif""", 'bml_vm.c 计数器')

rep("""static fix_t lin_get(int firstX, int lastX, fix_t firstY, fix_t lastY, int x)
{
    int dx = lastX - firstX;""",
    """static fix_t lin_get(int firstX, int lastX, fix_t firstY, fix_t lastY, int x)
{
    int dx = lastX - firstX;
    PCNT(lin);""", 'lin_get 计数')

io.open(p, 'w', encoding='utf-8', newline='').write(s)

# bml_number / bml_impl_run / bml_run_ref / get_speed / get_direction
import re
s = io.open(p, encoding='utf-8', newline='').read()


def rep2(pat, cnt, label):
    global s
    m = re.search(pat.replace('\n', LF), s)
    if not m:
        print('  MISS:', label)
        return
    ins = LF + '    PCNT(%s);' % cnt
    s = s[:m.end()] + ins + s[m.end():]
    print('  ok:', label)


rep2(r'static fix_t bml_number\(BmlImpl\* im, uint32_t node\)\s*\{', 'num', 'bml_number')
rep2(r'void bml_impl_run\(BmlImpl\* im\)\s*\{', 'impl', 'bml_impl_run')
rep2(r'static void bml_run_ref\(BmlImpl\* im, const uint32_t\* table\)\s*\{', 'ref', 'bml_run_ref')

io.open(p, 'w', encoding='utf-8', newline='').write(s)

# frame_sim.c：定义 + 打印
p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
old = """#ifdef RR_WIDE_PROF
uint32_t g_rw_mul, g_rw_div, g_rw_udiv, g_rw_isqrt, g_rw_grad;
#endif"""
new = """#ifdef RR_WIDE_PROF
uint32_t g_rw_mul, g_rw_div, g_rw_udiv, g_rw_isqrt, g_rw_grad;
uint32_t g_p_lin, g_p_num, g_p_impl, g_p_ref, g_p_spd, g_p_dir;
#endif"""
assert old.replace('\n', LF) in s, 'frame_sim 定义'
s = s.replace(old.replace('\n', LF), new.replace('\n', LF), 1)

old2 = """            g_rw_mul = g_rw_div = g_rw_udiv = g_rw_isqrt = g_rw_grad = 0u;
#endif"""
new2 = """            g_rw_mul = g_rw_div = g_rw_udiv = g_rw_isqrt = g_rw_grad = 0u;
            rr_printf("[rr]  vm/帧: lin %u num %u impl %u ref %u""" + BS + """n",
                      (unsigned)(g_p_lin / nwin), (unsigned)(g_p_num / nwin),
                      (unsigned)(g_p_impl / nwin), (unsigned)(g_p_ref / nwin));
            g_p_lin = g_p_num = g_p_impl = g_p_ref = g_p_spd = g_p_dir = 0u;
#endif"""
assert old2.replace('\n', LF) in s, 'frame_sim 打印'
s = s.replace(old2.replace('\n', LF), new2.replace('\n', LF), 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
