# -*- coding: utf-8 -*-
"""软件侧：op8 描述符 word10/13 传“半像素”线宽阈值（Q16.16 texel）。

阈值来源：像素中心到网格线的距离 < 半个像素才画线。半个像素在 texel 单位下 =
0.5*|grad u| = 0.5*kx/s_（u 每像素步进 = kx/s_，与世界旋转无关），
v 同理 = 0.5*ky/s_。数值与 tile 烘焙里用的 kx/ky/s_ 保持同一式子。
"""
import io

CRL = chr(13) + chr(10)
p = 'sim/draw2_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'

old = """    dd[0]=BL2_BG3; dd[1]=addr; dd[2]=g_fb; dd[3]=FB_W; dd[4]=FB_H;
    dd[6]=FB_STRIDE; dd[7]=g_clear_color; dd[8]=160; dd[16]=320;"""
new = """    dd[0]=BL2_BG3; dd[1]=addr; dd[2]=g_fb; dd[3]=FB_W; dd[4]=FB_H;
    dd[6]=FB_STRIDE; dd[7]=g_clear_color; dd[8]=160; dd[16]=320;
    {   /* 线宽阈值（RTL 的 u_half/v_half）：半个像素对应多少 texel。
         * |grad u| = kx/s_（与平面旋转无关），所以阈值是常数，不需要每层各给。 */
        const float mm = 15.0f / 25.0f;
        const float ss_ = D2_PX * mm;
        float kx_ = 64.0f / (float)g_bg[0].w, ky_ = 32.0f / (float)g_bg[0].h;
        dd[10] = (uint32_t)(int32_t)(0.5f * kx_ / ss_ * 65536.0f + 0.5f);
        dd[13] = (uint32_t)(int32_t)(0.5f * ky_ / ss_ * 65536.0f + 0.5f);
    }"""
assert old.replace('\n', CR) in s, 'bg3_submit'
s = s.replace(old.replace('\n', CR), new.replace('\n', CR), 1)
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok d2_bg3_submit 阈值')
