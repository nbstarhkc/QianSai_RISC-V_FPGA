# -*- coding: utf-8 -*-
"""日志里加"场上子弹数"（foe_count_alive），板端与 PC 端都加。"""
import io

BS = chr(92)
p = 'sim/frame_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
LF = '\n'

old = ('            rr_printf("[rr] tick %d nf %d tps %u st %d lives %d ship(%d,%d) cmds %d bbox %u cycles %u upd %u us build %u us sub %u us pres %u us wait %u ms uf %u fr %u' + BS + 'n",' + LF +
       '                      tick, nstep, tps, g_status, lives,')
new = ('            rr_printf("[rr] tick %d nf %d tps %u st %d lives %d ship(%d,%d) blt %d cmds %d bbox %u cycles %u upd %u us build %u us sub %u us pres %u us wait %u ms uf %u fr %u' + BS + 'n",' + LF +
       '                      tick, nstep, tps, g_status, lives,')
assert old in s, 'A'
s = s.replace(old, new, 1)

old2 = ('                      (int)(-(float)ship.y / FIELD_SCREEN_RATIO * D2_PX),' + LF +
        '                      d2_cmd_count(), (unsigned)d2_stats.px_bbox, (unsigned)blit2.est_cycles,')
new2 = ('                      (int)(-(float)ship.y / FIELD_SCREEN_RATIO * D2_PX),' + LF +
        '                      foe_count_alive(),' + LF +
        '                      d2_cmd_count(), (unsigned)d2_stats.px_bbox, (unsigned)blit2.est_cycles,')
assert old2 in s, 'B'
s = s.replace(old2, new2, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok 板端日志加 blt')
