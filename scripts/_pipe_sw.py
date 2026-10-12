from pathlib import Path
root = Path(r'C:\Users\31212\Desktop\riscv_hdmi\riscv_hdmi')
p = root / 'game_center/firmware/rrootage/foe_sim.c'
t = p.read_text(encoding='utf-8')

if 'g_foe_pipe' not in t:
    t = t.replace('int nowait = 0;',
'''int nowait = 0;
int g_foe_pipe = 0;
#define FPIPE(o) REG(0xF8100500u+(o))
static void foe_pipe_flush(void);''')

if 'foe_pipe_flush(void);' in t and 'static void foe_pipe_flush(void)\n{' not in t:
    # skip CPU move when pipe is on
    t = t.replace(
'''            fe->mx = mx * fe->xReverse;
            fe->my = my;
            fe->x += fe->mx;
            fe->y += my;
        }''',
'''            fe->mx = mx * fe->xReverse;
            fe->my = my;
            if (g_foe_pipe) { fe->px = fe->x; fe->py = fe->y; }
            else { fe->x += fe->mx; fe->y += fe->my; }
        }''')
    t = t.replace(
'''        if (g_foe_ship_hit && fe->spc != BATTERY && g_foe_ship_hit(fe)) {
            foe_remove_forced(fe);
            continue;
        }
        if (fe->px < -FIELD_WIDTH_8 / 2 || fe->px >= FIELD_WIDTH_8 / 2 ||
            fe->py < -FIELD_HEIGHT_8 / 2 || fe->py >= FIELD_HEIGHT_8 / 2) {''',
'''        if (!g_foe_pipe) {
        if (g_foe_ship_hit && fe->spc != BATTERY && g_foe_ship_hit(fe)) {
            foe_remove_forced(fe);
            continue;
        }
        if (fe->px < -FIELD_WIDTH_8 / 2 || fe->px >= FIELD_WIDTH_8 / 2 ||
            fe->py < -FIELD_HEIGHT_8 / 2 || fe->py >= FIELD_HEIGHT_8 / 2) {''')
    # close the if (!g_foe_pipe) before nf++
    t = t.replace('''            foe_remove_forced(fe);
            continue;
        }
        nf++;''',
'''            foe_remove_forced(fe);
            continue;
        }
        }
        nf++;''')
    t = t.replace('    interval = 16;',
'''    if (g_foe_pipe) foe_pipe_flush();
    interval = 16;''')
    t += '''
static void foe_pipe_flush(void)
{
    unsigned i, j;
    if (!g_foe_pipe) return;
    for (j = 0; j < FOE_MAX; j += 256) {
        unsigned page = 0;
        FPIPE(0x24) = 0;
        for (i = 0; i < 256; i++) {
            unsigned k = j + i;
            Foe* fe;
            if (k >= FOE_MAX) break;
            fe = &foes[k];
            if (!foe_live_flag[k]) {
                unsigned z; for (z = 0; z < 7; z++) FPIPE(0x28) = 0;
                page++; continue;
            }
            FPIPE(0x28) = (uint32_t)fe->x;
            FPIPE(0x28) = (uint32_t)fe->y;
            FPIPE(0x28) = (uint32_t)fe->mx;
            FPIPE(0x28) = (uint32_t)fe->my;
            FPIPE(0x28) = (fe->xReverse ? 2u : 0u) | 1u;
            FPIPE(0x28) = (uint32_t)fe->px;
            FPIPE(0x28) = (uint32_t)fe->py;
            page++;
        }
        while (page < 256) { unsigned z; for (z = 0; z < 7; z++) FPIPE(0x28) = 0; page++; }
        FPIPE(0x1c) = 256;
        FPIPE(0x04) = 1;
        while (FPIPE(0x04) & 1u) { }
        FPIPE(0x24) = 0;
        for (i = 0; i < 256; i++) {
            unsigned k = j + i;
            Foe* fe;
            uint32_t nx, ny, fl, px, py;
            if (k >= FOE_MAX) break;
            fe = &foes[k];
            nx = FPIPE(0x2c); ny = FPIPE(0x2c);
            (void)FPIPE(0x2c); (void)FPIPE(0x2c);
            fl = FPIPE(0x2c);
            px = FPIPE(0x2c); py = FPIPE(0x2c);
            if (!foe_live_flag[k]) continue;
            fe->px = (int)px; fe->py = (int)py;
            fe->x = (int)nx; fe->y = (int)ny;
            if (!(fl & 1u)) foe_remove_forced(fe);
        }
    }
}
'''
p.write_text(t, encoding='utf-8')
print('foe_sim hooked', 'foe_pipe_flush' in t)
