# -*- coding: utf-8 -*-
"""修正：阈值不在 d2_bg3_submit 里算（那里看不到 g_bg），改由 d2_bg_plane_tile
（它本来就有 cell_w/cell_h）记下来，bg3_submit 直接用。"""
import io

CRL = chr(13) + chr(10)
p = 'sim/draw2_sim.c'
s = io.open(p, encoding='utf-8', newline='').read()
CR = CRL if CRL in s else '\n'


def rep(old, new, label):
    global s
    o, n = old.replace('\n', CR), new.replace('\n', CR)
    if o in s:
        s = s.replace(o, n, 1)
        print('  ok:', label)
    else:
        print('  MISS:', label)


# 1) 撤掉刚才放错位置的阈值计算
rep("""    {   /* 线宽阈值（RTL 的 u_half/v_half）：半个像素对应多少 texel。
         * |grad u| = kx/s_（与平面旋转无关），所以阈值是常数，不需要每层各给。 */
        const float mm = 15.0f / 25.0f;
        const float ss_ = D2_PX * mm;
        float kx_ = 64.0f / (float)g_bg[0].w, ky_ = 32.0f / (float)g_bg[0].h;
        dd[10] = (uint32_t)(int32_t)(0.5f * kx_ / ss_ * 65536.0f + 0.5f);
        dd[13] = (uint32_t)(int32_t)(0.5f * ky_ / ss_ * 65536.0f + 0.5f);
    }""",
    """    dd[10] = (uint32_t)(int32_t)(g_bg_uhalf * 65536.0f + 0.5f);   /* 半个像素 = 多少 texel */
    dd[13] = (uint32_t)(int32_t)(g_bg_vhalf * 65536.0f + 0.5f);""", '撤掉错位计算')

# 2) 全局阈值 + 在 tile 里赋值
rep("""static uint32_t g_bg_tile_addr;""",
    """static uint32_t g_bg_tile_addr;
/* BG3 的线宽阈值（texel 单位）：像素中心到网格线的距离 < 半个像素才画线。
 * |grad u| = kx/s_（与平面旋转无关），所以两个阈值对所有层都相同。 */
static float g_bg_uhalf, g_bg_vhalf;""", '全局阈值声明')

rep("""    float kx = 64.0f / cell_w, ky = 32.0f / cell_h;      /* texel / 世界单位 */""",
    """    float kx = 64.0f / cell_w, ky = 32.0f / cell_h;      /* texel / 世界单位 */
    g_bg_uhalf = 0.5f * kx / s_;                        /* 半像素 = 0.5*|grad u| 个 texel */
    g_bg_vhalf = 0.5f * ky / s_;""", 'tile 里算阈值')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
