# -*- coding: utf-8 -*-
"""把 push_cmd 里的描述符自检（desc_problem）包进 -DRR_DESC_CHECK，并给定义体加 guard。
理由：每条命令一次 64 位乘除 + 6 个范围判断，几百条/帧是白花的 CPU（命令是程序生成的）。
诊断构建加 -DRR_DESC_CHECK 仍然全套校验。
"""
import io

P = 'sim/draw2_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else '\n'

OLD = CR.join([
 '    if (blit2.desc_count >= 4096) die("descriptor ring overflow (4096 cmds/frame)");',
 '    {',
 '        uint32_t end = 0;',
 '        int why = desc_problem(d, &end);',
 '        if (why)',
 '            fprintf(stderr,',
 '                    "[draw2] INVALID #%d why=%d op=%u src=%08x dst=%08x w=%u h=%u ss=%u ds=%u "',
 '                    "sw=%u sh=%u afop=%u flags=%u end=%08x' + chr(92) + 'n",',
 '                    (int)blit2.desc_count, why, d[0], d[1], d[2], d[3], d[4], d[5], d[6],',
 '                    d[16], d[17], d[18] & 7u, d[19], end);',
 '    }',
])
NEW = CR.join([
 '    if (blit2.desc_count >= 4096) die("descriptor ring overflow (4096 cmds/frame)");',
 '#ifdef RR_DESC_CHECK',
 '    {   /* 描述符合法性自检：诊断用。生产路径不跑 —— 每条命令一次 64 位乘除 + 6 个范围判断，',
 '         * 几百条/帧纯属白花（这些命令是本程序生成的，不是外部输入）。',
 '         * 需要时用 -DRR_DESC_CHECK 编译。 */',
 '        uint32_t end = 0;',
 '        int why = desc_problem(d, &end);',
 '        if (why)',
 '            fprintf(stderr,',
 '                    "[draw2] INVALID #%d why=%d op=%u src=%08x dst=%08x w=%u h=%u ss=%u ds=%u "',
 '                    "sw=%u sh=%u afop=%u flags=%u end=%08x' + chr(92) + 'n",',
 '                    (int)blit2.desc_count, why, d[0], d[1], d[2], d[3], d[4], d[5], d[6],',
 '                    d[16], d[17], d[18] & 7u, d[19], end);',
 '    }',
 '#endif',
])
assert OLD in s, 'push_cmd 自检块'
s = s.replace(OLD, NEW, 1)

OLD2 = 'static int desc_problem(const uint32_t d[20], uint32_t* end_out)'
NEW2 = '#ifdef RR_DESC_CHECK' + CR + OLD2
assert OLD2 in s, 'desc_problem 定义'
s = s.replace(OLD2, NEW2, 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('ok')
