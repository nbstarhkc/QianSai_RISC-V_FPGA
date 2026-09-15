# -*- coding: utf-8 -*-
"""把 SEC/SECU 的时间源换成可切换的 rdcycle（-DRR_SEC_RDCYCLE）。

动机：板上测出 boss 段 7.9ms，但同一段代码的重画（数据已热）只需 7.7ms —— 说明计时
被"墙钟"污染：CLINT 读走 APB/AHB，DMA 抢 AXI 时这个读会被拖慢。用 CPU 自己的
rdcycle（不碰总线）来量，才能得到真实的 CPU 忙碌周期。
"""
import io

NL = chr(10)
P = 'sim/frame_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL


def L(*xs):
    return NL.join(xs)


OLD = L(
 '#define SEC(i)  do { uint32_t _t = blit2_hal_tick(); g_sec[i]   += _t - g_sec_t; g_sec_t = _t; } while (0)',
 '#define SECU(i) do { uint32_t _t = blit2_hal_tick(); g_sec[8+(i)] += _t - g_sec_t; g_sec_t = _t; } while (0)')
NEW = L(
 '/* 时间源：默认 CLINT（墙钟 10ns/tick）；-DRR_SEC_RDCYCLE 改用 CPU 的 rdcycle。',
 ' * 两者差异巨大 ⇒ CLINT 读被总线仲裁拖慢，分节数据量的是墙钟而不是 CPU 忙碌。 */',
 '#ifdef RR_SEC_RDCYCLE',
 'static inline uint32_t sec_clock(void) { uint32_t c; __asm__ volatile("rdcycle %0" : "=r"(c)); return c; }',
 '#else',
 'static inline uint32_t sec_clock(void) { return blit2_hal_tick(); }',
 '#endif',
 '#define SEC(i)  do { uint32_t _t = sec_clock(); g_sec[i]   += _t - g_sec_t; g_sec_t = _t; } while (0)',
 '#define SECU(i) do { uint32_t _t = sec_clock(); g_sec[8+(i)] += _t - g_sec_t; g_sec_t = _t; } while (0)')
assert OLD.replace(NL, CR) in s, 'SEC 宏'
s = s.replace(OLD.replace(NL, CR), NEW.replace(NL, CR), 1)

# 两个基准点也换成 sec_clock
for old, new in (
    ('    g_sec_t = blit2_hal_tick();   /* 本逻辑步基准：帧间的 render/submit/present 不算进来 */',
     '    g_sec_t = sec_clock();   /* 本逻辑步基准 */'),
    ('    g_sec_t = blit2_hal_tick();' + NL + '#else' + NL + '    g_sec_clk = clock();',
     '    g_sec_t = sec_clock();' + NL + '#else' + NL + '    g_sec_clk = clock();'),
):
    o, n = old.replace(NL, CR), new.replace(NL, CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', old.strip()[:40])
    else:
        print('  MISS:', old.strip()[:40])

io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('done')
