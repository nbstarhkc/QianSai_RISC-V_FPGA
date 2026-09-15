#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""给 blit_dma_v2 加"门铃/批次"计数器，用来抓"引擎丢一批"的现行。

背景（本轮实测）：CPU 的 ring_wait 等不到 desc_done（done 比 expect 少 360 = 一整批），
而引擎 status=0xa（busy=0，空闲）—— 说明那一次门铃根本没被引擎启动。以前没有超时，
CPU 就永远卡在那里 = 板上表现"画面冻死、串口全静默"。

计数器（读寄存器，只读，不影响功能）：
  0xb8 db_ok    门铃被立即接受（引擎空闲）
  0xbc db_q     门铃被排队（引擎忙）
  0xc0 db_drop  门铃被忽略（ddr 未就绪或 desc_count==0）
  0xc4 q_over   排队的批次被后来的门铃覆盖（丢批的直接嫌疑）
  0xc8 batch    引擎完成并计数过的批次（FIN_OK + FIN_ERR）
  0xcc pend_run PEND_CHK 真正启动了排队的批次
"""
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def patch(rel, pairs):
    p = os.path.join(ROOT, rel)
    raw = open(p, 'rb').read()
    crlf = b'\r\n' in raw
    t = raw.decode('utf-8').replace('\r\n', '\n')
    for old, new in pairs:
        n = t.count(old)
        if n != 1:
            raise SystemExit('!! %s: expect 1 match, got %d:\n%s' % (rel, n, old[:140]))
        t = t.replace(old, new)
    open(p, 'wb').write(t.replace('\n', '\r\n').encode('utf-8') if crlf else t.encode('utf-8'))
    print('patched', rel)


# 1) 计数器声明
patch('board/rtl/blit_dma_v2.v', [(
    """reg [1:0] boot_cbsel;
reg       boot_config;""",
    """reg [1:0] boot_cbsel;
reg       boot_config;
// 门铃/批次计数器（只读诊断，抓"引擎丢一批"的现行）
reg [31:0] cnt_db_ok, cnt_db_q, cnt_db_drop, cnt_q_over, cnt_batch, cnt_pend_run;""",
)])
# 2) 门铃分支计数
patch('board/rtl/blit_dma_v2.v', [(
    """     if(pwdata[2] && ddr_ready && desc_count>0) begin
      if(!busy) begin""",
    """     if(pwdata[2] && ddr_ready && desc_count>0) begin
      if(!busy) begin
       cnt_db_ok<=cnt_db_ok+1;""",
)])
patch('board/rtl/blit_dma_v2.v', [(
    """      end else begin
       // 引擎忙：排队，当前批结束后自动启动（CPU 不必自旋等 idle）
       pend_v<=1'b1; pend_base<=desc_base; pend_count<=desc_count;
      end""",
    """      end else begin
       // 引擎忙：排队，当前批结束后自动启动（CPU 不必自旋等 idle）
       cnt_db_q<=cnt_db_q+1;
       if(pend_v) cnt_q_over<=cnt_q_over+1;   // 已在排队：这一批会被覆盖丢掉
       pend_v<=1'b1; pend_base<=desc_base; pend_count<=desc_count;
      end""",
)])
patch('board/rtl/blit_dma_v2.v', [(
    """     end
    end
   endcase
  end
  case(state)
   CHECK_MUL: begin""",
    """     end else if(pwdata[2]) cnt_db_drop<=cnt_db_drop+1;   // 门铃但 desc_count==0
    end
   endcase
  end
  case(state)
   CHECK_MUL: begin""",
)])
# 3) FIN_OK / FIN_ERR 各计一次批次
patch('board/rtl/blit_dma_v2.v', [(
    """   FIN_OK: begin""",
    """   FIN_OK: begin
     cnt_batch<=cnt_batch+1;""",
)])
patch('board/rtl/blit_dma_v2.v', [(
    """   FIN_ERR: begin""",
    """   FIN_ERR: begin
     cnt_batch<=cnt_batch+1;""",
)])
# 4) PEND_CHK 启动排队批次时计数
patch('board/rtl/blit_dma_v2.v', [(
    """   PEND_CHK: if(pend_v) begin""",
    """   PEND_CHK: if(pend_v) begin
     cnt_pend_run<=cnt_pend_run+1;""",
)])
# 5) 复位清零
patch('board/rtl/blit_dma_v2.v', [(
    """  boot_cbsel<=0; boot_config<=0;""",
    """  boot_cbsel<=0; boot_config<=0;
  cnt_db_ok<=0; cnt_db_q<=0; cnt_db_drop<=0; cnt_q_over<=0; cnt_batch<=0; cnt_pend_run<=0;""",
)])
# 6) 读译码暴露（0xb8..0xcc）
patch('board/rtl/blit_dma_v2.v', [(
    """  16'hb4: prdata={22'b0,i_cfg_error_n,boot_config,6'b0,boot_cbsel}; // 应用中心：镜像号/触发/配置正常""",
    """  16'hb4: prdata={22'b0,i_cfg_error_n,boot_config,6'b0,boot_cbsel}; // 应用中心：镜像号/触发/配置正常
  16'hb8: prdata=cnt_db_ok;
  16'hbc: prdata=cnt_db_q;
  16'hc0: prdata=cnt_db_drop;
  16'hc4: prdata=cnt_q_over;
  16'hc8: prdata=cnt_batch;
  16'hcc: prdata=cnt_pend_run;""",
)])
print('OK')
