# -*- coding: utf-8 -*-
"""P0-1：门铃队列化 —— 引擎忙的时候也收门铃，CPU 不再空转等 idle。

现状：门铃（0x08 bit2）在 RTL 里被 `!busy` 卡死，引擎一次只吃一批；CPU 只能提前
一帧，之后必须在 ring_wait_idle() 里自旋 —— 板上实测 sub 段 4.6-5.4 ms/帧（占
20ms 帧的 25%），这段时间 CPU 什么都不干。

改法：加 1 深提交队列 pend_v/pend_base/pend_count。
  - 门铃时若 idle → 立刻开始（行为不变）；
  - 若 busy → 把 {desc_base,desc_count} 存进 pend_*，当前批结束后自动启动；
  - 纹理缓存失效（tex_valid/large_valid/tex_replace）从“门铃时”移到“每批开始时”
    （忙的时候门铃不能立刻清标签，否则会把正在用的缓存清掉）；
  - STATUS bit4 = pend_v，给软件一个防御位。
软件侧的环纪律本来就保证“同一时刻最多 1 个 pending”（双环 + 回收到 2 帧前的批），
所以 1 深队列够用；软件只需去掉提交前的自旋，并在 pend_v 时退化为等待。

两份 blit_dma_v2.v（board/rtl 与 rtl/）必须同步。
"""
import io

OLD_STATE = """localparam IDLE=0, CHECK_MUL=1, CHECK_ADD=2, CHECK=3, ACHK=4, ACHK2=5,
           RUN=6, ASTAGE=7, ARENDER=8, QF_AR=9, QF_RD=10, QLOAD=11,
           FIN_OK=12, FIN_ERR=13, BGWAIT=14, SPWAIT=15;"""
NEW_STATE = """localparam IDLE=0, CHECK_MUL=1, CHECK_ADD=2, CHECK=3, ACHK=4, ACHK2=5,
           RUN=6, ASTAGE=7, ARENDER=8, QF_AR=9, QF_RD=10, QLOAD=11,
           FIN_OK=12, FIN_ERR=13, BGWAIT=14, SPWAIT=15, PEND_CHK=16;"""

OLD_DECL = """reg [31:0] qf_base, qf_count;"""
NEW_DECL = """reg [31:0] qf_base, qf_count;
// 1 深提交队列：引擎忙时收下的下一个批（{desc_base,desc_count} 在门铃那一刻锁存）
reg        pend_v;
reg [31:0] pend_base, pend_count;"""

OLD_STATUS = """ 16'h04: prdata={27'b0,ddr_ready,error,done,busy};"""
NEW_STATUS = """ 16'h04: prdata={26'b0,pend_v,ddr_ready,error,done,busy};   // bit4 = 已有排队批"""

OLD_RESET = """  desc_base<=0; desc_count<=0; desc_done<=0; desc_idx<=0; qf_base<=0; qf_count<=0; in_queue<=0; active_rect<=0;"""
NEW_RESET = """  desc_base<=0; desc_count<=0; desc_done<=0; desc_idx<=0; qf_base<=0; qf_count<=0; in_queue<=0; active_rect<=0;
  pend_v<=1'b0; pend_base<=0; pend_count<=0;"""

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
       done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
       sequence_id<=sequence_id+1;
       qf_base<=desc_base; qf_count<=desc_count;   // 锁存本批参数
       desc_idx<=0; in_queue<=1;
       dbeat<=0;qerror<=0;
       state<=QF_AR;
      end else begin
       // 引擎忙：排队，等当前批结束后自动启动（CPU 不必自旋等 idle）
       pend_v<=1'b1; pend_base<=desc_base; pend_count<=desc_count;
      end
     end"""

OLD_CACHEINV = """     if((pwdata[0] || pwdata[2]) && !busy) begin tex_valid<=0;large_valid<=0; tex_replace<=0; end"""
NEW_CACHEINV = """     if(pwdata[0] && !busy) begin tex_valid<=0;large_valid<=0; tex_replace<=0; end
     // 门上门的纹理缓存失效移到“每批开始”时做（见 PEND_CHK 与门铃立即启动处）"""

# 门铃立即启动时也要清缓存标签（原 pwdata[2]&&!busy 分支的语义）
OLD_DOORBELL_CACHE = """      if(!busy) begin
       done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
       sequence_id<=sequence_id+1;
       qf_base<=desc_base; qf_count<=desc_count;   // 锁存本批参数"""
NEW_DOORBELL_CACHE = """      if(!busy) begin
       tex_valid<=0; large_valid<=0; tex_replace<=0;   // 新批开始：清纹理缓存标签
       done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
       sequence_id<=sequence_id+1;
       qf_base<=desc_base; qf_count<=desc_count;   // 锁存本批参数"""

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


def patch(path):
    s = io.open(path, encoding='utf-8', newline='').read()
    CR = '\r\n' if '\r\n' in s else '\n'

    def rep(old, new, label):
        nonlocal s
        o, n = old.replace('\n', CR), new.replace('\n', CR)
        if o in s:
            s = s.replace(o, n, 1)
            print('  ok:', label)
        else:
            print('  MISS:', label)

    rep(OLD_STATE, NEW_STATE, 'PEND_CHK 状态')
    rep(OLD_DECL, NEW_DECL, 'pend 寄存器')
    rep(OLD_STATUS, NEW_STATUS, 'STATUS bit4')
    rep(OLD_RESET, NEW_RESET, 'reset')
    rep(OLD_CACHEINV, NEW_CACHEINV, '缓存失效只留 start')
    rep(OLD_DOORBELL, NEW_DOORBELL, '门铃可排队')
    rep(OLD_DOORBELL_CACHE, NEW_DOORBELL_CACHE, '立即启动清缓存')
    rep(OLD_FIN_OK, NEW_FIN_OK, 'FIN_OK → PEND_CHK')
    rep(OLD_FIN_ERR, NEW_FIN_ERR, 'FIN_ERR → PEND_CHK + PEND_CHK 本体')
    io.open(path, 'w', encoding='utf-8', newline='').write(s)


for p in ('board/rtl/blit_dma_v2.v', 'rtl/blit_dma_v2.v'):
    print('==', p)
    patch(p)
