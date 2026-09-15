# -*- coding: utf-8 -*-
"""补完门铃队列的最后两处（FIN_OK / FIN_ERR → PEND_CHK）。
这两个块的第一行还有 `dbeat<=0;qerror<=0;`（上一轮加的），之前的模式没带上。"""
import io

OLD_FIN_OK = """   FIN_OK: begin
    dbeat<=0;qerror<=0;
    done<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=IDLE; end
     else state<=QF_AR;
    end else state<=IDLE;
   end"""
NEW_FIN_OK = """   FIN_OK: begin
    dbeat<=0;qerror<=0;
    done<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=PEND_CHK; end
     else state<=QF_AR;
    end else state<=PEND_CHK;
   end"""

OLD_FIN_ERR = """   FIN_ERR: begin
    dbeat<=0;qerror<=0;
    done<=1; error<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=IDLE; end
     else begin error<=0; state<=QF_AR; end
    end else state<=IDLE;
   end"""
NEW_FIN_ERR = """   FIN_ERR: begin
    dbeat<=0;qerror<=0;
    done<=1; error<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=PEND_CHK; end
     else begin error<=0; state<=QF_AR; end
    end else state<=PEND_CHK;
   end
   // 一批结束：若门铃期间有新批排队，就地启动（否则回 IDLE）
   PEND_CHK: begin
    if(pend_v) begin
     pend_v<=1'b0;
     tex_valid<=0; large_valid<=0; tex_replace<=0;   // 新批开始：清纹理缓存标签
     qf_base<=pend_base; qf_count<=pend_count;
     desc_idx<=0; in_queue<=1;
     done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
     sequence_id<=sequence_id+1;
     dbeat<=0; qerror<=0;
     state<=QF_AR;
    end else state<=IDLE;
   end"""

for p in ('board/rtl/blit_dma_v2.v', 'rtl/blit_dma_v2.v'):
    s = io.open(p, encoding='utf-8', newline='').read().replace('\r\n', '\n')
    for old, new, name in ((OLD_FIN_OK, NEW_FIN_OK, 'FIN_OK'),
                           (OLD_FIN_ERR, NEW_FIN_ERR, 'FIN_ERR+PEND_CHK')):
        if old in s:
            s = s.replace(old, new, 1)
            print('  ok:', name)
        elif new in s:
            print('  已应用:', name)
        else:
            print('  MISS:', name)
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('done')
