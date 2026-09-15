# -*- coding: utf-8 -*-
"""BG3 场外不写（op8 field_only）：游戏内两侧 160px 是静态底色，每帧白写 153.6k px。

实测：引擎 1.65M cycles/帧（16.5ms）> CPU 12.3ms ⇒ 引擎已是瓶颈；BG3 全宽 307.2k px
纯写 ≈ 5.7ms，其中两侧 153.6k px（≈2.8ms）每帧内容完全相同。

做法：
- bg3_engine 新增 field_only：x 从 field_x 开始、到 field_x+field_w 结束（只写场地）。
  u/v 的语义不变 —— 原来 u0 就定义为“场地左边界处的 u”，所以起点改成 field_x 时
  u 直接就是对的（无需补偿）。
- blit_dma_v2 用 op8 描述符的 word5 bit0（op8 不用 ss）传这个开关。
- 软件：只在 IN_GAME 打开；进入任何状态的头 2 帧强制全宽（把上一状态的残留擦掉）。
"""
import io

NL = chr(10)

# ---------------- RTL: bg3_engine ----------------
OLD_PORT = ' input wire [31:0] u_half,v_half,'
NEW_PORT = NL.join([
 ' input wire [31:0] u_half,v_half,',
 ' input wire field_only,'])

OLD_BODY = NL.join([
 'reg [31:0] pixel;',
 'integer k,j;',
 'always @* begin',
 ' pixel=clear_color;',
 ' if(x>=field_x && x-field_x<field_w) begin'])
NEW_BODY = NL.join([
 'reg [31:0] pixel;',
 'integer k,j;',
 '// field_only：只写场地 [field_x, field_x+field_w) 这一段，场外保持上一帧内容',
 '// （游戏内两侧只有静态底色，省掉 160×480 的纯写）。u0/v0 原本就定义为场地左边界',
 '// 处的 u/v，所以起点改成 field_x 后累加器的初值无需补偿。',
 'wire [31:0] row_end = field_only ? (field_x+field_w) : width;',
 'always @* begin',
 ' pixel=clear_color;',
 ' if(x>=field_x && x-field_x<field_w) begin'])

OLD_REMAIN = 'wire [31:0] remain=width-x;'
NEW_REMAIN = 'wire [31:0] remain=row_end-x;'

OLD_INIT = NL.join([
 '   INIT: begin',
 '    x<=0;y<=0;rowbase<=dst;'])
NEW_INIT = NL.join([
 '   INIT: begin',
 '    x<=field_only ? field_x : 32\'d0;y<=0;rowbase<=dst;'])

OLD_ADV = '    if(x==width) begin'
NEW_ADV = '    if(x==row_end) begin'

for p in ('board/rtl/bg3_engine.v', 'rtl/bg3_engine.v'):
    s = io.open(p, encoding='utf-8', newline='').read()
    CR = '\r\n' if '\r\n' in s else NL
    n = 0
    for old, new, name in ((OLD_PORT, NEW_PORT, 'port'),
                           (OLD_BODY, NEW_BODY, 'row_end'),
                           (OLD_REMAIN, NEW_REMAIN, 'remain'),
                           (OLD_INIT, NEW_INIT, 'INIT'),
                           (OLD_ADV, NEW_ADV, 'ADV')):
        o, nn = old.replace(NL, CR), new.replace(NL, CR)
        if o in s:
            s = s.replace(o, nn, 1)
            n += 1
        else:
            print('  MISS %s: %s' % (p, name))
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
    print('%s: %d/5 处' % (p, n))

# ---------------- RTL: blit_dma_v2 接线 ----------------
OLD_WIRE = ' .u_half(cfg_m00),.v_half(cfg_m11),   // op8 借 word10/13 传“半像素”线宽阈值（仿射路径不用这两字）'
NEW_WIRE = NL.join([
 ' .u_half(cfg_m00),.v_half(cfg_m11),   // op8 借 word10/13 传“半像素”线宽阈值（仿射路径不用这两字）',
 ' .field_only(cfg_ss[0]),              // op8 借 word5 bit0：只写场地（场外是静态底色）'])
for p in ('board/rtl/blit_dma_v2.v', 'rtl/blit_dma_v2.v'):
    s = io.open(p, encoding='utf-8', newline='').read()
    CR = '\r\n' if '\r\n' in s else NL
    o, nn = OLD_WIRE.replace(NL, CR), NEW_WIRE.replace(NL, CR)
    assert o in s, p
    s = s.replace(o, nn, 1)
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
    print('ok 接线', p)

# ---------------- 软件：draw2_sim d2_bg3_submit ----------------
P = 'sim/draw2_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL
old = 'void d2_bg3_submit(void)'
new = NL.join([
 'static int g_bg3_field_only;',
 'void d2_bg3_set_field_only(int on) { g_bg3_field_only = on ? 1 : 0; }',
 'void d2_bg3_submit(void)'])
assert old in s
s = s.replace(old, new.replace(NL, CR), 1)
old2 = '    dd[6]=FB_STRIDE; dd[7]=g_clear_color; dd[8]=160; dd[16]=320;'
new2 = NL.join([
 '    dd[6]=FB_STRIDE; dd[7]=g_clear_color; dd[8]=160; dd[16]=320;',
 '    dd[5]=(uint32_t)(g_bg3_field_only ? 1u : 0u);   /* op8: bit0 = 只写场地 */'])
assert old2 in s, 'dd5'
s = s.replace(old2, new2.replace(NL, CR), 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('ok draw2_sim d2_bg3_set_field_only')

# 头文件声明
P = 'sim/draw2_sim.h'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL
old3 = 'void d2_bg3_submit(void);'
new3 = NL.join([
 'void d2_bg3_submit(void);',
 'void d2_bg3_set_field_only(int on);   /* 1 = 只写场地（场外是静态底色，省 153.6k px/帧） */'])
assert old3 in s, 'decl'
s = s.replace(old3, new3.replace(NL, CR), 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('ok draw2_sim.h')

# ---------------- 软件：frame_sim 调用 ----------------
P = 'sim/frame_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL
old4 = '        d2_bg_collect(1); draw_background(); d2_bg_collect(0);'
new4 = NL.join([
 '        /* 游戏内两侧是静态底色：只写场地；换状态的头 2 帧强制全宽，擦掉上一状态的残留 */',
 '        {',
 '            static int last_st = -1, full = 2;',
 '            if (g_shell_status != last_st) { last_st = g_shell_status; full = 2; }',
 '            else if (full > 0) full--;',
 '            d2_bg3_set_field_only((g_shell_status == 1 && full == 0) ? 1 : 0);',
 '        }',
 '        d2_bg_collect(1); draw_background(); d2_bg_collect(0);'])
assert old4 in s, 'frame_sim 调用'
s = s.replace(old4, new4.replace(NL, CR), 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('ok frame_sim 开关')
print('done')
