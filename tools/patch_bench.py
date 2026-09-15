# -*- coding: utf-8 -*-
"""板端微基准：整数 mul / div / 64 位 mul 各多少周期（判断要不要绕开除法）。
放在 CAL（vsync 校准）之后打印。RR_BENCH 时才编入。
"""
import io

CRL = chr(13) + chr(10)
p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'

anchor = """    /* CPU/引擎并行：双描述符环交替。第 N 帧的命令在引擎还在画第 N-1 帧时就建好，"""
bench = """#ifdef RR_BENCH
    {   /* 整数乘除基准：MULDIV_EXT 关着的话 div 可能是软件模拟（几千周期）*/
        volatile int va = 1234567, vb = 7, vr = 0;
        volatile int64_t wa = 123456789012345LL, wr = 0;
        uint32_t b0, b1, bi;
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 2000; bi++) vr += va * vb;
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH mul32: %u cycle/op\\n", (unsigned)((b1 - b0) / 2000u / 10u));
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 2000; bi++) vr += va / vb;
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH div32: %u cycle/op\\n", (unsigned)((b1 - b0) / 2000u / 10u));
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 2000; bi++) wr += wa * (int64_t)vb;
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH mul64: %u cycle/op\\n", (unsigned)((b1 - b0) / 2000u / 10u));
        b0 = blit2_hal_tick();
        for (bi = 0; bi < 2000; bi++) wr += wa / (int64_t)vb;
        b1 = blit2_hal_tick();
        rr_printf("[rr] BENCH div64: %u cycle/op\\n", (unsigned)((b1 - b0) / 2000u / 10u));
        (void)vr; (void)wr;
    }
#endif

    /* CPU/引擎并行：双描述符环交替。第 N 帧的命令在引擎还在画第 N-1 帧时就建好，"""

assert anchor in s, 'anchor'
s = s.replace(anchor, bench.replace('\n', CR), 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok bench')
