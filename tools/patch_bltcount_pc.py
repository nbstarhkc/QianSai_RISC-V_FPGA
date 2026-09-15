# -*- coding: utf-8 -*-
"""PC 端每帧行加"场上子弹数"（密度核对：1 步/帧，所以 tick 轴 == 板上逻辑步轴）。"""
import io

BS = chr(92)
p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
LF = '\n'

old = '    printf("# tick cmds_affine cmds_rect bbox_px est_cycles cum_cmds' + BS + 'n");'
new = '    printf("# tick blt cmds_affine cmds_rect bbox_px est_cycles cum_cmds' + BS + 'n");'
assert old in s, 'hdr'
s = s.replace(old, new, 1)

old2 = ('                printf("%6d %8d %8d %9ld %12llu %10llu' + BS + 'n",' + LF +
        '                       tick, d2_stats.cmds_affine, d2_stats.cmds_rect, d2_stats.px_bbox,')
new2 = ('                printf("%6d %5d %8d %8d %9ld %12llu %10llu' + BS + 'n",' + LF +
        '                       tick, foe_count_alive(), d2_stats.cmds_affine, d2_stats.cmds_rect, d2_stats.px_bbox,')
assert old2 in s, 'row'
s = s.replace(old2, new2, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok PC 端每帧行加 blt')
