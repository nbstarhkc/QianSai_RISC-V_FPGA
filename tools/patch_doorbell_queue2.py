# -*- coding: utf-8 -*-
"""补完门铃队列补丁的剩余 4 处（文件里混了 CRLF/LF，先归一化成 LF 再匹配）。"""
import io

OLD_DOORBELL = """     if(pwdata[2] && !busy && ddr_ready && desc_count>0) begin
      done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
      sequence_id<=sequence_id+1;
      qf_base<=desc_base; qf_count<=desc_count;   // 锁存本批参数
      desc_idx<=0; in_queue<=1;
      dbeat<=0;qerror<=0;
      state<=QF_AR;
     end"""
NEW_DOORBELL = """     if(pwdata[2] && ddr_ready && desc_count>0) begin
      if(!busy) begin
       tex_valid<=0; large_valid<=0; tex_replace<=0;   // 新批开始：清纹理缓存标签
       done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
       sequence_id<=sequence_id+1;
       qf_base<=desc_base; qf_count<=desc_count;   // 锁存本批参数
       desc_idx<=0; in_queue<=1;
       dbeat<=0;qerror<=0;
       state<=QF_AR;
      end else begin
       // 引擎忙：排队，当前批结束后自动启动（CPU 不必自旋等 idle）
       pend_v<=1'b1; pend_base<=desc_base; pend_count<=desc_count;
      end
     end"""

OLD_FIN_OK = """   FIN_OK: begin
    done<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=IDLE; end
     else state<=QF_AR;
    end else state<=IDLE;
   end"""
NEW_FIN_OK = """   FIN_OK: begin
    done<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=PEND_CHK; end
     else state<=QF_AR;
    end else state<=PEND_CHK;
   end"""

OLD_FIN_ERR = """   FIN_ERR: begin
    done<=1; error<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=IDLE; end
     else begin error<=0; state<=QF_AR; end
    end else state<=IDLE;
   end"""
NEW_FIN_ERR = """   FIN_ERR: begin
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
    s = io.open(p, encoding='utf-8', newline='').read()
    s = s.replace('\r\n', '\n')          # 归一化（原文件本来就混着两种）
    n_ok = 0
    for old, new, name in ((OLD_DOORBELL, NEW_DOORBELL, '门铃可排队'),
                           (OLD_FIN_OK, NEW_FIN_OK, 'FIN_OK'),
                           (OLD_FIN_ERR, NEW_FIN_ERR, 'FIN_ERR+PEND_CHK')):
        if old in s:
            s = s.replace(old, new, 1)
            n_ok += 1
        elif new in s:
            print('  已应用:', name)
        else:
            print('  MISS:', name)
    io.open(p, 'w', encoding='utf-8', newline='').write(s)
    print('%s: 新应用 %d 处' % (p, n_ok))
