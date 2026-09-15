# -*- coding: utf-8 -*-
"""修 BG3 场外不写带来的堆积：把绘制范围钉死成“场地 + 32px 边带”。

现象（用户实测 + 抓帧确认）：弹幕中心到场地边界（世界 ±40960 → 屏幕 x≈478）才被移除，
精灵本身会溢出到两侧；实测溢出一直伸到 x=563（越界 83px）。原版每帧重画侧栏所以看不见，
BG3 场外不写之后这些像素再也没人擦 → 永久堆积。

做法：
- BG3 的 field_only 增加“边带 bleed”：写 [field_x-bleed, field_x+field_w+bleed)。
  边带里 u/v 不推进（原设计就是“出了场地 u 不动”），所以边带写的是纯底色、无网格，
  进入场地时 u 正好是场地左边界的值 —— 网格不会错位。
  bleed 从 op8 描述符 word5 的 bit[15:8] 传（bit0 仍是 field_only）。
- 软件把一切绘制（精灵/线段/三角形/实心矩形）裁剪到同一范围 [128,512)：
  这样“画出去的东西”永远落在“每帧会重画的范围”内 → 两侧永远不会脏。
  32px 边带也覆盖了游戏内 HUD 的溢出（boss 计时到 x≈504、护盾数字到 ≈486）。
"""
import io

NL = chr(10)

# ---------------- RTL ----------------
OLD_ROWEND = NL.join([
 '// field_only：只写场地 [field_x, field_x+field_w)，场外保持上一帧内容（游戏内两侧',
 '// 只有静态底色，省掉 160x480 的纯写）。u0/v0 原本就定义为场地左边界处的 u/v，',
 '// 所以起点改成 field_x 后累加器初值无需补偿。',
 'wire [31:0] row_end = field_only ? (field_x+field_w) : width;'])
NEW_ROWEND = NL.join([
 '// field_only：只写 [field_x-bleed, field_x+field_w+bleed)，外侧保持上一帧内容',
 '// （游戏内两侧只有静态底色，省掉整屏纯写）。bleed 是给 HUD/精灵溢出留的边带。',
 '// u0/v0 原本就定义为场地左边界处的 u/v，而边带里 u/v 不推进（原设计如此），',
 '// 所以边带写的是纯底色、进入场地时 u 正好对 —— 网格不会错位。',
 'wire [31:0] row_begin = field_only ? (field_x-bleed) : 32\'d0;',
 'wire [31:0] row_end   = field_only ? (field_x+field_w+bleed) : width;'])
OLD_PORT = NL.join([
 ' input wire [31:0] u_half,v_half,',
 ' input wire field_only,'])
NEW_PORT = NL.join([
 ' input wire [31:0] u_half,v_half,',
 ' input wire field_only,',
 ' input wire [7:0] bleed,'])
OLD_INIT = "    x<=field_only ? field_x : 32'd0;y<=0;rowbase<=dst;"
NEW_INIT = "    x<=row_begin;y<=0;rowbase<=dst;"

for p in ('board/rtl/bg3_engine.v', 'rtl/bg3_engine.v'):
    s = io.open(p, encoding='utf-8', newline='').read()
    CR = '\r\n' if '\r\n' in s else NL
    n = 0
    for old, new, name in ((OLD_ROWEND, NEW_ROWEND, 'row_begin/end'),
                           (OLD_PORT, NEW_PORT, 'bleed 端口'),
                           (OLD_INIT, NEW_INIT, 'INIT')):
        o, nn = old.replace(NL, CR), new.replace(NL, CR)
        if o in s:
            s = s.replace(o, nn, 1)
            n += 1
        else:
            print('  MISS %s %s' % (p, name))
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
    print('%s: %d/3' % (p, n))

# blit_dma_v2 接线
OLD_W = ' .field_only(cfg_ss[0]),              // op8 借 word5 bit0：只写场地（场外是静态底色）'
NEW_W = NL.join([
 ' .field_only(cfg_ss[0]),              // op8 借 word5 bit0：只写场地（外侧是静态底色）',
 ' .bleed(cfg_ss[15:8]),                // word5 bit[15:8]：边带宽度（给 HUD/精灵溢出留的）'])
for p in ('board/rtl/blit_dma_v2.v', 'rtl/blit_dma_v2.v'):
    s = io.open(p, encoding='utf-8', newline='').read()
    CR = '\r\n' if '\r\n' in s else NL
    o, nn = OLD_W.replace(NL, CR), NEW_W.replace(NL, CR)
    assert o in s, p
    s = s.replace(o, nn, 1)
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
    print('ok 接线', p)

# ---------------- 软件：裁剪 ----------------
P = 'sim/draw2_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL


def rep(old, new, label):
    global s
    o, n = old.replace(NL, CR), new.replace(NL, CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


# 全局裁剪范围
rep(NL.join([
 'static int32_t g_inv_dpx;   /* (1/D2_PX) 的 s16.16，d2_cache_cells 里算 */']),
    NL.join([
     'static int32_t g_inv_dpx;   /* (1/D2_PX) 的 s16.16，d2_cache_cells 里算 */',
     '',
     '/* 绘制裁剪范围：BG3 每帧只重画 [cli0, cli1)，所以任何画出去的东西都必须落在这段里，',
     ' * 否则会永久留在屏上（实测：弹幕会溢出场地 83px，两侧就堆积了）。',
     ' * 只在游戏内生效，边带 32px 覆盖 HUD 溢出。 */',
     'int g_cli0 = 0, g_cli1 = FB_W;',
     'void d2_set_clip_x(int x0, int x1) { g_cli0 = x0; g_cli1 = x1; }']),
    '裁剪全局')

# 四个发射器的 bbox 裁剪（都插在“右边界夹紧”之后）
CLIP = NL.join([
 '',
 '    /* 裁剪到 BG3 每帧会重画的范围（见 g_cli0/g_cli1）*/',
 '    if (g_cli0 > 0 || g_cli1 < FB_W) {',
 '        if (x0 < g_cli0) { bw -= (g_cli0 - x0); x0 = g_cli0; }',
 '        if (x0 + bw > g_cli1) bw = g_cli1 - x0;',
 '        if (bw <= 0) return;',
 '    }',
])
# 左边界形式：if (x0 < 0) { bw += x0; x0 = 0; }  +  if (x0+bw > FB_W) bw = FB_W - x0;
OLD_CLAMP_A = NL.join([
 '    if (x0 < 0) { bw += x0; x0 = 0; }',
 '    if (y0 < 0) { bh += y0; y0 = 0; }',
 '    if (x0 + bw > FB_W) bw = FB_W - x0;',
 '    if (y0 + bh > FB_H) bh = FB_H - y0;'])
NEW_CLAMP_A = OLD_CLAMP_A + CLIP
# 另一种写法：if (x0 < 0) { bw += x0; x0 = 0; }\n    if (y0 < 0) { bh += y0; y0 = 0; }\n    if (x0 + bw > FB_W) bw = FB_W - x0;
cnt = s.count(OLD_CLAMP_A.replace(NL, CR))
s = s.replace(OLD_CLAMP_A.replace(NL, CR), NEW_CLAMP_A.replace(NL, CR))
print('  bbox 裁剪插入 %d 处' % cnt)
io.open(P, 'w', encoding='utf-8', newline='').write(s)

# 头文件
P = 'sim/draw2_sim.h'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL
old = 'void d2_bg3_set_field_only(int on);   /* 1 = 只写场地（场外是静态底色，省 153.6k px/帧） */'
new = NL.join([
 'void d2_bg3_set_field_only(int on);   /* 1 = 只写场地（外侧是静态底色，省整屏纯写） */',
 'void d2_set_clip_x(int x0, int x1);   /* 绘制裁剪范围，必须与 bg3 的重画范围一致 */'])
assert old in s
s = s.replace(old, new.replace(NL, CR), 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('  ok draw2_sim.h')

# d2_bg3_submit 传 bleed
P = 'sim/draw2_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL
old = '    dd[5]=(uint32_t)(g_bg3_field_only ? 1u : 0u);   /* op8: bit0 = 只写场地 */'
new = '    dd[5]=(uint32_t)(g_bg3_field_only ? 1u : 0u) | ((uint32_t)g_bg3_bleed << 8);   /* bit0=只写场地, bit[15:8]=边带 */'
assert old in s
s = s.replace(old, new, 1)
s = s.replace('static int g_bg3_field_only;', 'static int g_bg3_field_only;\nstatic int g_bg3_bleed = 32;', 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('  ok bleed 传参')

# frame_sim：游戏内设置裁剪
P = 'sim/frame_sim.c'
s = io.open(P, encoding='utf-8', newline='').read()
CR = '\r\n' if '\r\n' in s else NL
old = NL.join([
 '#ifdef RR_NO_BG3FIELD',
 '            d2_bg3_set_field_only(0);',
 '#else',
 '            d2_bg3_set_field_only((g_shell_status == 1 && full == 0) ? 1 : 0);',
 '#endif'])
new = NL.join([
 '            {   /* 边带 32px：BG3 只重画 [128,512)，所以绘制也必须裁到同一段，',
 '                 * 否则溢出像素没人擦（弹幕会永久堆在两侧）。*/',
 '                int fo = 0;',
 '#ifndef RR_NO_BG3FIELD',
 '                fo = (g_shell_status == 1 && full == 0) ? 1 : 0;',
 '#endif',
 '                d2_bg3_set_field_only(fo);',
 '                d2_set_clip_x(fo ? 128 : 0, fo ? 512 : FB_W);',
 '            }'])
assert old.replace(NL, CR) in s, 'frame_sim 开关'
s = s.replace(old.replace(NL, CR), new.replace(NL, CR), 1)
io.open(P, 'w', encoding='utf-8', newline='').write(s)
print('  ok frame_sim 裁剪')
print('done')
