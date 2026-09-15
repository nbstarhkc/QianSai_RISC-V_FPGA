# -*- coding: utf-8 -*-
"""BG3 接线补丁：把 op8 的 word10/13（cfg_m00/cfg_m11）接到 bg3_engine 的
u_half/v_half 端口。两份 blit_dma_v2.v 必须同步。"""
import io

OLD = """ .clear_color(cfg_color),.field_x(cfg_key),.field_w(cfg_sw),.cap(burst_cap),
"""
NEW = """ .clear_color(cfg_color),.field_x(cfg_key),.field_w(cfg_sw),.cap(burst_cap),
 .u_half(cfg_m00),.v_half(cfg_m11),   // op8 借 word10/13 传“半像素”线宽阈值（仿射路径不用这两字）
"""

for p in ('board/rtl/blit_dma_v2.v', 'rtl/blit_dma_v2.v'):
    s = io.open(p, encoding='utf-8', newline='').read()
    if OLD.format() in s:
        s = s.replace(OLD, NEW, 1)
        io.open(p, 'w', encoding='utf-8', newline='').write(s)
        print('ok', p)
    else:
        print('MISS', p)
        i = s.find('bg3_engine u_bg3')
        print(repr(s[i:i + 330]))
