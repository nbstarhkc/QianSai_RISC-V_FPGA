// tb_kitsp.sv — kit 敌人身体 op9（raw=1）路径逐拍验证。
// A 段：raw=1 描述符语义对拍——sprite_batch 实际产出的 20 字 vs
//       ① raw 通路相位参考模型（字级），② enemy_identity 的 u/v 线性映射
//       与包围盒（语义级：u(X,Y) 两点重合 + CPU 盒 ⊆ RTL 盒）。
// B 段：环交错撕裂复现（kit g_sp_kit=1 有敌人卡死的根因）——sp_draw_cell
//       的 4 颗一组环槽与普通环命令（death/player）交错时，旧喂入器不收口
//       半组：ring_slot 同一槽被 op4/op9 字互相覆盖 + 幽灵 commit 提交陈旧槽。
//       期望观测：描述符撕裂/引擎不排空/越界写（复现确认，不计入 PASS）。
// C 段：同交错序列 + sp_flush 收口（= hw.c ring_slot hook 的行为）——
//       期望：描述符逐字正确、次序严格、队列排空。
// PASS 判据 = A 段全对 + C 段全对。
// iverilog 兼容：task/function 间用模块级变量传参（端口只收普通向量）。
`timescale 1ns/1ps
module tb_kitsp;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;

// ---------------- behavioural AXI4 slave（B 跟 WLAST；越界写不回 B） ----------------
localparam NW=32'h300000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction

reg [15:0] paddr=0; reg psel=0, penable=0, pwrite=0; reg [31:0] pwdata=0;
wire [31:0] prdata_q, prdata_sb; wire pready_q, pready_sb, pslverr_q, pslverr_sb, irq_q;
wire sb_busy_w;
wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready=0;
wire [63:0] wdata; wire [7:0] wstrb; wire wlast, wvalid; reg wready=0;
reg [1:0] bresp=0; reg bvalid=0; wire bready=1;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready=0;
reg [63:0] rdata=0; reg [1:0] rresp=0; reg rlast=0, rvalid=0; wire rready;
wire [31:0] f_araddr; wire [7:0] f_arlen; wire [2:0] f_arsize; wire f_arvalid;
reg [127:0] f_rdata; reg [1:0] f_rresp; reg f_rlast=0, f_rvalid=0; wire f_rready;
wire m_fill; wire [31:0] m_fill_color; wire [15:0] perf_events;
wire sb_stb_we_w; wire [4:0] sb_stb_idx_w; wire [31:0] sb_stb_data_w; wire sb_go_w;
wire fe_we_w; wire [1:0] fe_slot_w; wire [31:0] fe_data_w; wire fe_kick_w;

reg [31:0] waddr_r; reg [8:0] wpx_left; reg wactive=0; reg wburst_oow=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg rstate=0;
reg f_arready_r=0; reg [31:0] f_addr_r; reg [2:0] f_beat; reg f_active=0;
integer oow_writes=0;                 // 越界写统计（真实 fabric 无 B → 引擎楔死的模型）
localparam WIN_LO=32'h00100000, WIN_HI=32'h00500000;

task automatic put_px(input [31:0] a, input [31:0] p, input [3:0] be);
begin
 if(be[0]) mem[idx(a)][7:0]   = p[7:0];
 if(be[1]) mem[idx(a)][15:8]  = p[15:8];
 if(be[2]) mem[idx(a)][23:16] = p[23:16];
 if(be[3]) mem[idx(a)][31:24] = p[31:24];
end
endtask


// 2px/拍读模型（与桥引擎侧契约一致）：一拍两字，跨 128 位行界(字对位 3)或末字单发
wire rd_pair = (raddr_r[3:2]!=2'd3) && (rcnt+8'd1 <= rlen_r);
always @(posedge clk) begin
 if(reset) begin wactive<=0; bvalid<=0; rstate<=0; rvalid<=0; f_active<=0; f_arready_r<=0; f_rvalid<=0; awready<=1; wready<=1; wburst_oow<=0; end
 else begin
  if(bvalid && bready) bvalid<=0;
  if(awvalid && awready) begin waddr_r<=awaddr; wpx_left<={1'b0,awlen}+9'd1; wactive<=1; wburst_oow<=0; end
  if(wactive && wvalid && wready) begin
   if(waddr_r < WIN_LO || waddr_r >= WIN_HI) begin wburst_oow<=1; oow_writes=oow_writes+1; end
   if(wstrb[7:4]!=4'b0 && wpx_left>1) begin
    put_px(waddr_r, wdata[31:0], wstrb[3:0]);
    put_px(waddr_r+4, wdata[63:32], (wstrb[7:4]==4'h8) ? 4'h0 : wstrb[7:4]);
    waddr_r <= waddr_r+8; wpx_left <= wpx_left-2;
   end else begin
    put_px(waddr_r, wdata[31:0], wstrb[3:0]);
    waddr_r <= waddr_r+4; wpx_left <= wpx_left-1;
   end
   if(wlast) begin
    wactive<=0;
    if(!wburst_oow && waddr_r>=WIN_LO && waddr_r<WIN_HI) bvalid<=1;   // 越界突发不回 B（楔死模型）
   end
  end
  if(rstate==0) begin
   if(arvalid && arready) begin raddr_r<=araddr; rlen_r<=arlen; rcnt<=0; rstate<=1; arready<=0; end
   else if(!arready) arready<=1;
  end else begin
   if(!rvalid) begin rvalid<=1; rdata<={mem[idx(raddr_r)+(rd_pair?1:0)],mem[idx(raddr_r)]}; rresp<=0; rlast<=((rcnt+(rd_pair?1:0))==rlen_r); end
   else if(rvalid && rready) begin
    rvalid<=0; raddr_r<=raddr_r+(rd_pair?8:4);
    if(rcnt+(rd_pair?1:0)>=rlen_r) rstate<=0; else rcnt<=rcnt+(rd_pair?2:1);
   end
  end
  if(f_arvalid && f_arready_r) begin f_addr_r<=f_araddr; f_beat<=0; f_active<=1; f_arready_r<=0; end
  else if(!f_arready_r && !f_active) f_arready_r<=1;
  if(f_active && f_rvalid && f_rready) begin
   f_rvalid<=0;
   if(f_beat==4) f_active<=0; else f_beat<=f_beat+1;
  end else if(f_active && !f_rvalid) begin
   f_rvalid<=1;
   f_rdata<={mem[idx(f_addr_r)+3],mem[idx(f_addr_r)+2],mem[idx(f_addr_r)+1],mem[idx(f_addr_r)]};
   f_rlast<=(f_beat==4);
   f_addr_r<=f_addr_r+16;
  end
 end
end

// ---------------- DUT ----------------
blit_queue_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) dut_q(
 .clk(clk), .reset(reset), .ddr_ready(1'b1),
 .paddr(paddr), .psel(psel && paddr[15:8]!=8'h09), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata_q), .pready(pready_q), .pslverror(pslverr_q), .irq(irq_q),
 .m_awaddr(awaddr), .m_awlen(awlen), .m_awvalid(awvalid), .m_awready(awready),
 .m_wdata(wdata), .m_wstrb(wstrb), .m_wlast(wlast), .m_wvalid(wvalid), .m_wready(wready),
 .m_bresp(bresp), .m_bvalid(bvalid), .m_bready(bready),
 .m_araddr(araddr), .m_arlen(arlen), .m_arvalid(arvalid), .m_arready(arready),
 .m_rdata(rdata), .m_rresp(rresp), .m_rlast(rlast), .m_rvalid(rvalid), .m_rready(rready),
 .f_araddr(f_araddr), .f_arlen(f_arlen), .f_arsize(f_arsize), .f_arvalid(f_arvalid), .f_arready(f_arready_r),
 .f_rdata(f_rdata), .f_rresp(f_rresp), .f_rlast(f_rlast), .f_rvalid(f_rvalid), .f_rready(f_rready),
 .m_fill(m_fill), .m_fill_color(m_fill_color), .perf_events(perf_events),
 .sb_stb_we(sb_stb_we_w), .sb_stb_idx(sb_stb_idx_w), .sb_stb_data(sb_stb_data_w),
 .sb_go(sb_go_w),
 .fe_we(fe_we_w), .fe_slot(fe_slot_w), .fe_data(fe_data_w), .fe_kick(fe_kick_w),
 .sp_idle(!sb_busy_w)
);
sprite_batch #(.NSPR(16),.NCELL(32)) dut_sb(
 .clk(clk), .reset(reset),
 .paddr(paddr[7:0]), .psel(psel && paddr[15:8]==8'h09), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata_sb), .pready(pready_sb), .pslverr(pslverr_sb),
 .sb_stb_we(sb_stb_we_w), .sb_stb_idx(sb_stb_idx_w), .sb_stb_data(sb_stb_data_w),
 .sb_go(sb_go_w),
 .fe_we(fe_we_w), .fe_slot(fe_slot_w), .fe_data(fe_data_w), .fe_kick(fe_kick_w),
 .busy(sb_busy_w),
 .sp_push(1'b0), .sp_sx(32'd0), .sp_sy(32'd0), .sp_sc(32'd0), .sp_inv(32'd0),
 .sp_ang(10'd0), .sp_cell(6'd0), .sp_alpha(8'd0), .sp_ready()
);

// ---------------- APB 驱动（端口只收普通向量） ----------------
task wr(input [15:0] a, input [31:0] d);
begin
 @(negedge clk); paddr=a; pwdata=d; pwrite=1; psel=1; penable=0;
 @(negedge clk); penable=1;
 if(paddr[15:8]==8'h09) wait(pready_sb===1'b1); else wait(pready_q===1'b1);
 @(negedge clk); psel=0; penable=0; pwrite=0;
end
endtask
task rd(input [15:0] a, output [31:0] d);
begin
 @(negedge clk); paddr=a; pwrite=0; psel=1; penable=0;
 @(negedge clk); penable=1;
 if(paddr[15:8]==8'h09) begin wait(pready_sb===1'b1); d=prdata_sb; end
 else begin wait(pready_q===1'b1); d=prdata_q; end
 @(negedge clk); psel=0; penable=0; pwrite=0;
end
endtask

// ---------------- 捕获 Q_CONFIG 流（child 描述符与普通命令全收） ----------------
localparam EXPN=8192;
reg [31:0] gotq [0:EXPN-1];
integer got_n=0, got_desc=0, integ_bad=0;
reg capture_on=0;
reg [31:0] cap_w [0:19];
always @(posedge clk) begin
 // op9 标记流只有 word0=9（随后转 Q_SPFEED），不是描述符字，不收
 if(!reset && capture_on && dut_q.state==3'd1
    && !(dut_q.index==0 && dut_q.cmd_word===32'd9 && !dut_q.child_mode)) begin
  cap_w[dut_q.index] = dut_q.cmd_word;
  gotq[got_n] = dut_q.cmd_word; got_n = got_n+1;
  if(dut_q.index==5'd19) begin
   got_desc = got_desc+1;
   if(cap_w[0]!==32'd4 || cap_w[6]!==32'd2560 || cap_w[3]>32'd640 || cap_w[4]>32'd480
      || cap_w[2]<32'h00100000 || cap_w[2]>=32'h00500000
      || cap_w[10]!==32'd128 || cap_w[11][15:0]==0 || cap_w[11][15:0]>64
      || cap_w[11][31:16]==0 || cap_w[11][31:16]>64) begin
    integ_bad=integ_bad+1;
    if(integ_bad<6) $display("[%0t] TEAR desc#%0d w0=%08x w2=%08x wh=(%0d,%0d) w6=%08x",
      $time, got_desc, cap_w[0], cap_w[2], cap_w[3], cap_w[4], cap_w[6]);
   end
  end
 end
end

// ---------------- cell 几何 + raw=1 参考模型（模块级传参） ----------------
integer cw_[0:31], ch_[0:31], ax_[0:31], ay_[0:31], crx_[0:31], cry_[0:31], ccw_[0:31], cch_[0:31];
reg [31:0] src_ [0:31];
integer k_sx, k_sy, k_flip, k_cell;
reg [31:0] k_tint, k_add;
reg k_emit;
integer k_x0, k_y0, k_bw, k_bh, k_u0, k_v0, k_du, k_dv, k_ru, k_rv;
reg [31:0] k_src, k_twth;

task ref_kit_desc;      // raw=1、ang=0、sc=inv=1、crop 盒、位置=中心
 integer w,h,ox,oy,cw2,ch2,ocx0,ocx1,ocy0,ocy1;
 integer x0f,y0f,x1f,y1f,x0,y0,bw,bh,px,py;
 integer ia,ib,ic,id,udx,udy;
 begin
  k_emit=0;
  w=cw_[k_cell]; h=ch_[k_cell]; cw2=ccw_[k_cell]; ch2=cch_[k_cell];
  ox=(crx_[k_cell]*2+cw2)-w; oy=(cry_[k_cell]*2+ch2)-h;
  ia = k_flip ? -65536 : 65536; ib = 0; ic = 0; id = 65536;
  /* RTL raw=1：盒=crop 矩形（c_axay={oy,ox}、c_box={ch2,cw2}），
     ocx0=(ox-cw2)>>>1、ocx1=ocx0+cw2；u0f 仍用全纹理 w/h，不动。 */
  ocx0=(ox-cw2)>>>1; ocx1=ocx0+cw2;
  ocy0=(oy-ch2)>>>1; ocy1=ocy0+ch2;
  px = k_sx + (k_flip ? -ocx0 : ocx0); py = k_sy + ocy0;
  x0f=px; x1f=px; y0f=py; y1f=py;
  px = k_sx + (k_flip ? -ocx1 : ocx1); py = k_sy + ocy0;
  if(px<x0f)x0f=px; if(px>x1f)x1f=px; if(py<y0f)y0f=py; if(py>y1f)y1f=py;
  px = k_sx + (k_flip ? -ocx1 : ocx1); py = k_sy + ocy1;
  if(px<x0f)x0f=px; if(px>x1f)x1f=px; if(py<y0f)y0f=py; if(py>y1f)y1f=py;
  px = k_sx + (k_flip ? -ocx0 : ocx0); py = k_sy + ocy1;
  if(px<x0f)x0f=px; if(px>x1f)x1f=px; if(py<y0f)y0f=py; if(py>y1f)y1f=py;
  x0=x0f-1; y0=y0f-1; bw=x1f+2-x0; bh=y1f+2-y0;
  if(x0<0) begin bw=bw+x0; x0=0; end
  if(y0<0) begin bh=bh+y0; y0=0; end
  if(x0+bw>640) bw=640-x0;
  if(y0+bh>360) bh=360-y0;              // raw：kit 屏 640×360
  if(bw<=0 || bh<=0 || bw>4096 || bh>4096) k_emit=0;
  else begin
  udx=x0-k_sx; udy=y0-k_sy;
  k_x0=x0; k_y0=y0; k_bw=bw; k_bh=bh;
  k_u0 = ia*udx + ib*udy + (w*32768) + (k_flip ? -32768 : 32768);
  k_v0 = ic*udx + id*udy + (h*32768) + 32768;
  k_du=ia; k_dv=ic; k_ru=ib; k_rv=id;
  k_src=src_[k_cell]; k_twth=(h<<16)|w;
  k_emit=1;
  end
 end
endtask

// ---------------- enemy_identity 参考（CPU 路径）：u/v 映射 + 盒 ----------------
integer e_x0,e_y0,e_x1,e_y1,e_emit;
integer e_X, e_Y;
function integer e_u;    // u(X)（Q16 纹素）
 begin
  e_u = (k_flip ? (-65536*(e_X-k_sx) + cw_[k_cell]*32768 - 32768)
                : ( 65536*(e_X-k_sx) + cw_[k_cell]*32768 + 32768));
 end
endfunction
function integer e_v;
 begin
  e_v = 65536*(e_Y-k_sy) + ch_[k_cell]*32768 + 32768;
 end
endfunction
task ref_enemy_box;
 integer w,h,cw2,ch2,ox,oy,bx,by,ex,ey;
 begin
  w=cw_[k_cell]; h=ch_[k_cell]; cw2=ccw_[k_cell]; ch2=cch_[k_cell];
  ox=(crx_[k_cell]*2+cw2)-w; oy=(cry_[k_cell]*2+ch2)-h;
  bx = k_sx*256 + (k_flip ? (-256*ox)/2 : (256*ox)/2);
  by = k_sy*256 + 128*oy;
  ex = (256*cw2+1)/2; ey = (256*ch2+1)/2;
  e_x0=(bx-ex)>>>8; e_y0=(by-ey)>>>8; e_x1=(bx+ex+255)>>>8; e_y1=(by+ey+255)>>>8;
  if(e_x0<0)e_x0=0; if(e_y0<0)e_y0=0;
  if(e_x1>640)e_x1=640; if(e_y1>360)e_y1=360;
  e_emit = (e_x1>e_x0 && e_y1>e_y0);
 end
endtask

// ---------------- 环模型（C 的 ring_slot/ring_commit/sp_draw_cell/sp_flush 协议） ----------------
localparam RINGBASE=32'h00200000;
integer rsub_cur=0;      // 模型 r_submitted（绝对）
integer sp_open=0;       // 模型 sp_cnt
integer sp_base=0;       // 开组槽的绝对序号
integer good_mode=0;
integer exp_on=0;
reg [31:0] expq [0:EXPN-1];
integer exp_n=0;
// 模块级传参槽
integer w_slot, w_idx; reg [31:0] w_data;
integer emit_which;
integer f_sx, f_sy, f_flip, f_cell, f_check; reg [31:0] f_tint, f_add;
integer wd_budget, wd_ok, wd_quiet;
reg [31:0] rd_d;

task ring_w;
begin
 mem[idx(RINGBASE + ((w_slot & 63)<<12)) + w_idx] = w_data;
end
endtask

task model_flush;        // sp_flush：补齐空弹 + commit
 integer k;
begin
 if(sp_open!=0) begin
  for(k=sp_open;k<4;k=k+1) begin
   w_slot=sp_base; w_idx=1+4*k; w_data={16'd30000,16'd30000}; ring_w;
   w_idx=2+4*k; w_data=32'd0; ring_w;
   w_idx=3+4*k; w_data=32'd0; ring_w;
   w_idx=4+4*k; w_data=32'd0; ring_w;
  end
  sp_open=0; rsub_cur=rsub_cur+1;
 end
end
endtask

// 普通 op4 环命令（death/player/阴影）；good_mode 时先收口（= ring_slot hook）
task model_ring_emit;
begin
 if(good_mode) model_flush;
 w_slot=rsub_cur;
 w_idx=0;  w_data=32'd4; ring_w;
 w_idx=1;  w_data=32'h00361000; ring_w;
 w_idx=2;  w_data=32'h00100000 + (100+emit_which)*2560 + 200*4; ring_w;
 w_idx=3;  w_data=32'd16; ring_w; w_idx=4; w_data=32'd16; ring_w;
 w_idx=5;  w_data=32'd0; ring_w; w_idx=6; w_data=32'd2560; ring_w;
 w_idx=7;  w_data=32'd0; ring_w; w_idx=8; w_data=32'd0; ring_w;
 w_idx=9;  w_data=32'd14336; ring_w; w_idx=10; w_data=32'd128; ring_w;
 w_idx=11; w_data=(32'd16<<16)|32'd16; ring_w;
 w_idx=12; w_data=32'h00010000; ring_w; w_idx=13; w_data=32'h00010000; ring_w;
 w_idx=14; w_data=32'h00010000; ring_w; w_idx=15; w_data=32'h00010000; ring_w;
 w_idx=16; w_data=32'd0; ring_w; w_idx=17; w_data=32'd0; ring_w;
 w_idx=18; w_data=(32'd255<<24)|32'hffffff; ring_w;
 w_idx=19; w_data=32'h86000000; ring_w;
 rsub_cur=rsub_cur+1;
 if(exp_on) begin
  expq[exp_n]=32'd4; exp_n=exp_n+1;
  expq[exp_n]=32'h00361000; exp_n=exp_n+1;
  expq[exp_n]=32'h00100000 + (100+emit_which)*2560 + 200*4; exp_n=exp_n+1;
  expq[exp_n]=32'd16; exp_n=exp_n+1; expq[exp_n]=32'd16; exp_n=exp_n+1;
  expq[exp_n]=32'd0; exp_n=exp_n+1; expq[exp_n]=32'd2560; exp_n=exp_n+1;
  expq[exp_n]=32'd0; exp_n=exp_n+1; expq[exp_n]=32'd0; exp_n=exp_n+1;
  expq[exp_n]=32'd14336; exp_n=exp_n+1; expq[exp_n]=32'd128; exp_n=exp_n+1;
  expq[exp_n]=(32'd16<<16)|32'd16; exp_n=exp_n+1;
  expq[exp_n]=32'h00010000; exp_n=exp_n+1; expq[exp_n]=32'h00010000; exp_n=exp_n+1;
  expq[exp_n]=32'h00010000; exp_n=exp_n+1; expq[exp_n]=32'h00010000; exp_n=exp_n+1;
  expq[exp_n]=32'd0; exp_n=exp_n+1; expq[exp_n]=32'd0; exp_n=exp_n+1;
  expq[exp_n]=(32'd255<<24)|32'hffffff; exp_n=exp_n+1;
  expq[exp_n]=32'h86000000; exp_n=exp_n+1;
 end
end
endtask

// 一颗 kit 身体（sp_draw_cell 的环协议：开组槽=rsub 不推进，满 4 commit）
task kit_feed;
 integer u0c, v0c, u1c, v1c;
 begin
  k_sx=f_sx; k_sy=f_sy; k_flip=f_flip; k_cell=f_cell; k_tint=f_tint; k_add=f_add;
  if(sp_open==0) begin
   sp_base = rsub_cur;              // ring_slot()：取 rsub 处的槽，不推进
   w_slot=sp_base; w_idx=0; w_data=32'd9; ring_w;
  end
  w_slot=sp_base; w_idx=1+4*sp_open; w_data={f_sy[15:0],f_sx[15:0]}; ring_w;
  w_idx=2+4*sp_open; w_data=f_tint; ring_w;
  w_idx=3+4*sp_open; w_data=f_add; ring_w;
  w_idx=4+4*sp_open;
  w_data=(32'd1<<25) | ((f_flip?32'd1:32'd0)<<24)
       | (((f_cell>>5)&1)<<23) | (((f_tint>>24)&255)<<15) | ((f_cell&31)<<10);
  ring_w;
  sp_open=sp_open+1;
  if(sp_open==4) begin sp_open=0; rsub_cur=rsub_cur+1; end   // ring_commit()
  if(f_check) begin
   ref_kit_desc; ref_enemy_box;
   // CPU 有墨而 RTL 丢弃 = 丢像素（绝不允许）。RTL 多画只覆盖 crop 之外的
   // 全透明区（crop=透明包围盒），alpha=0 采样被抑制，像素等价。
   if(e_emit && !k_emit) begin
    errors=errors+1;
    $display("[%0t] ERROR ink lost (%0d,%0d) flip=%0d cell=%0d cpu=(%0d,%0d..%0d,%0d)",
             $time, f_sx, f_sy, f_flip, f_cell, e_x0, e_y0, e_x1, e_y1);
   end
   if(k_emit) begin
    expq[exp_n]=32'd4;              exp_n=exp_n+1;
    expq[exp_n]=k_src;              exp_n=exp_n+1;
    expq[exp_n]=32'h00100000 + k_y0*2560 + k_x0*4; exp_n=exp_n+1;
    expq[exp_n]=k_bw;               exp_n=exp_n+1;
    expq[exp_n]=k_bh;               exp_n=exp_n+1;
    expq[exp_n]=32'd0;              exp_n=exp_n+1;
    expq[exp_n]=32'd2560;           exp_n=exp_n+1;
    expq[exp_n]=32'd0;              exp_n=exp_n+1;
    expq[exp_n]=32'd0;              exp_n=exp_n+1;
    expq[exp_n]=32'd14336;          exp_n=exp_n+1;
    expq[exp_n]=32'd128;            exp_n=exp_n+1;
    expq[exp_n]=k_twth;             exp_n=exp_n+1;
    expq[exp_n]=k_u0;               exp_n=exp_n+1;
    expq[exp_n]=k_v0;               exp_n=exp_n+1;
    expq[exp_n]=k_du;               exp_n=exp_n+1;
    expq[exp_n]=k_dv;               exp_n=exp_n+1;
    expq[exp_n]=k_ru;               exp_n=exp_n+1;
    expq[exp_n]=k_rv;               exp_n=exp_n+1;
    expq[exp_n]=k_tint;             exp_n=exp_n+1;
    expq[exp_n]=k_add;              exp_n=exp_n+1;
    // 语义校验：u/v 线性映射在盒对角两点与 enemy_identity 一致
    u0c = k_u0; v0c = k_v0;
    u1c = k_u0 + k_du*(k_bw-1) + k_ru*(k_bh-1);
    v1c = k_v0 + k_dv*(k_bw-1) + k_rv*(k_bh-1);
    e_X=k_x0; e_Y=k_y0;
    if(u0c!==e_u() || v0c!==e_v()) begin
     errors=errors+1;
     $display("[%0t] ERROR uv map p0 mismatch (%0d,%0d) flip=%0d cell=%0d u %0d/%0d v %0d/%0d",
       $time, f_sx, f_sy, f_flip, f_cell, u0c, e_u(), v0c, e_v());
    end
    e_X=k_x0+k_bw-1; e_Y=k_y0+k_bh-1;
    if(u1c!==e_u() || v1c!==e_v()) begin
     errors=errors+1;
     $display("[%0t] ERROR uv map p1 mismatch (%0d,%0d) flip=%0d cell=%0d u %0d/%0d v %0d/%0d",
       $time, f_sx, f_sy, f_flip, f_cell, u1c, e_u(), v1c, e_v());
    end
    // CPU 盒 ⊆ RTL 盒（裁剪不影响像素的前提；CPU 无墨时无需包含）
    if(e_emit && (e_x0<k_x0 || e_y0<k_y0 || e_x1>k_x0+k_bw || e_y1>k_y0+k_bh)) begin
     errors=errors+1;
     $display("[%0t] ERROR box not covering cpu(%0d,%0d..%0d,%0d) rtl(%0d,%0d + %0dx%0d)",
       $time, e_x0,e_y0,e_x1,e_y1, k_x0,k_y0,k_bw,k_bh);
    end
    // crop 收紧：RTL 盒只许比 CPU 盒多 ±1 包围盒垫边（透明区），不得回到全纹理盒
    if(e_emit && k_x0>0 && k_y0>0 && k_x0+k_bw<640 && k_y0+k_bh<360
       && e_x0>0 && e_y0>0 && e_x1<640 && e_y1<360) begin
     if(e_x0-k_x0>2 || e_y0-k_y0>2 || (k_x0+k_bw)-e_x1>2 || (k_y0+k_bh)-e_y1>2) begin
      errors=errors+1;
      $display("[%0t] ERROR box overdraw beyond pad cpu(%0d,%0d..%0d,%0d) rtl(%0d,%0d + %0dx%0d)",
        $time, e_x0,e_y0,e_x1,e_y1, k_x0,k_y0,k_bw,k_bh);
     end
     if(k_bw>ccw_[k_cell]+3 || k_bh>cch_[k_cell]+3) begin
      errors=errors+1;
      $display("[%0t] ERROR box not cropped cell=%0d rtl %0dx%0d crop %0dx%0d",
        $time, f_cell, k_bw, k_bh, ccw_[k_cell], cch_[k_cell]);
     end
    end
   end
  end
 end
endtask

task wait_stream;   // 等描述符流抓完（排空检查前必须等取指真正开始/结束）
 integer guard;
begin
 guard=0;
 while(got_desc*20 < exp_n && guard < wd_budget) begin @(posedge clk); guard=guard+1; end
end
endtask

task wait_drain;
 integer guard; reg [31:0] st;
begin
 wd_ok=1; guard=0; st=32'hffffffff;
 while(((st & 32'h0000001f)!=0 || (st & 32'h00000100)!=0) && guard<wd_budget) begin
  rd(16'h0058, st); guard=guard+1;
 end
 if((st & 32'h1f)!=0 || (st & 32'h100)!=0) wd_ok=0;
 if(st & 32'h200) begin
  wd_ok=0;
  if(!wd_quiet) begin errors=errors+1; $display("[%0t] ERROR queue fault st=%08x", $time, st); end
 end
end
endtask

task prog_cells;
 integer i;
begin
 for(i=0;i<28;i=i+1) begin
  wr(16'h0910, i[31:0]);
  wr(16'h0914, src_[i]);
  wr(16'h0918, {ch_[i][15:0], cw_[i][15:0]});
  wr(16'h091c, {ay_[i][15:0], ax_[i][15:0]});          /* 锚点（raw=1 不用） */
  wr(16'h0934, {cch_[i][7:0], ccw_[i][7:0], cry_[i][7:0], crx_[i][7:0]}); /* crop {ch,cw,sy,sx} */
 end
 wr(16'h0940, 32'h00100000);
 wr(16'h0944, 32'd14336);
 wr(16'h0948, 32'd128);
 wr(16'h094c, 32'd640<<16);
end
endtask

task do_reset;
 integer s, w;
begin
 capture_on=0; exp_n=0; got_n=0; got_desc=0; integ_bad=0; oow_writes=0;
 reset=1; repeat(20) @(posedge clk); reset=0; repeat(10) @(posedge clk);
 wr(16'h0054, 32'd1);
 rsub_cur=0; sp_open=0;
 wr(16'h00b0, RINGBASE);
 // 环槽全部预填“毒描述符”（合法 op4 但 stride=0xffffffff）：幽灵 commit 提交的
 // 陈旧槽必被取指执行 → 撕裂/越界写可观测；正常提交的槽会被真数据覆盖。
 for(s=0;s<64;s=s+1) begin
  w_slot=s;
  w_idx=0; w_data=32'd4; ring_w; w_idx=1; w_data=32'h00361000; ring_w;
  w_idx=2; w_data=32'h00100000; ring_w; w_idx=3; w_data=32'd8; ring_w;
  w_idx=4; w_data=32'd8; ring_w; w_idx=5; w_data=32'd0; ring_w;
  w_idx=6; w_data=32'hffffffff; ring_w;                    // ds=毒
  for(w=7;w<20;w=w+1) begin w_idx=w; w_data=32'd0; ring_w; end
  w_idx=11; w_data=(32'd16<<16)|32'd16; ring_w;
 end
end
endtask

integer i, b_tear, b_drained, b_oow;
task feed1;               // 用 f_* 组装一颗并喂入
begin
 kit_feed;
end
endtask
initial begin
 for(i=0;i<28;i=i+1) begin
  cw_[i]=3+(i*7)%62; ch_[i]=3+(i*11)%62;
  ax_[i]=cw_[i]/2; ay_[i]=ch_[i]/2;
  ccw_[i]=1+(i*5)%(cw_[i]); cch_[i]=1+(i*3)%(ch_[i]);
  crx_[i]=(i*13)%(cw_[i]-ccw_[i]+1); cry_[i]=(i*17)%(ch_[i]-cch_[i]+1);
  src_[i]=32'h00360000 + i*32'h1000;
 end
 for(i=0;i<32'h20000;i=i+4) mem[idx(32'h00360000+i)] = $random;

 // ============ A 段：raw=1 描述符语义 ============
 do_reset; prog_cells;
 capture_on=1;
 for(i=0;i<64;i=i+1) begin
  f_sx=80+((i*37)%560); f_sy=20+((i*53)%320); f_flip=i&1; f_cell=(i*3)%28;
  f_tint=((i%2) ? 32'hffff0000 : 32'hffffffff);           // burn 红/白
  f_add=((((i*7)%7)*85)/2) * 32'h010101;                   // kit_hit_add 7 档
  f_check=1; kit_feed;
 end
 f_sx=-40; f_sy=-30; f_flip=0; f_cell=0; f_tint=32'hffffffff; f_add=0; f_check=1; kit_feed;
 f_sx=700; f_sy=400; f_flip=1; f_cell=1; f_tint=32'hffffffff; f_add=0; f_check=1; kit_feed;
 f_sx=639; f_sy=359; f_flip=0; f_cell=2; f_tint=32'hffffffff; f_add=0; f_check=1; kit_feed;
 model_flush;
 wr(16'h00b4, rsub_cur);
 wd_budget=400000; wait_stream; wait_drain;
 if(!wd_ok) begin errors=errors+1; $display("A WEDGE: queue not drained"); end
 if(integ_bad!=0) begin errors=errors+1; $display("A TEAR: %0d broken descriptors", integ_bad); end
 if(got_desc*20 != exp_n) begin
  errors=errors+1; $display("A COUNT got_desc=%0d exp_words=%0d", got_desc, exp_n);
 end else begin
  for(i=0;i<exp_n;i=i+1) if(gotq[i]!==expq[i]) begin
   errors=errors+1;
   if(errors<20) $display("A WORD[%0d] got=%08x exp=%08x", i, gotq[i], expq[i]);
  end
 end
 $display("A done: %0d descriptors, errors=%0d", got_desc, errors);

 // ============ B 段：环交错撕裂复现（坏收口=旧固件行为，仅报告） ============
 do_reset; prog_cells;
 capture_on=1; good_mode=0; exp_on=0;
 f_sx=100; f_sy=100; f_flip=0; f_cell=0; f_tint=32'hffffffff; f_add=0; f_check=0; kit_feed;
 f_sx=200; f_sy=120; f_flip=0; f_cell=1; f_tint=32'hffffffff; f_add=0; kit_feed;
 emit_which=1; model_ring_emit;                          // death：抢同一槽 → 撕裂
 f_sx=300; f_sy=140; f_cell=2; kit_feed;                  // 写已提交槽 + 幽灵 commit
 f_sx=400; f_sy=160; f_cell=3; kit_feed;
 f_sx=500; f_sy=180; f_flip=1; f_cell=4; kit_feed;
 emit_which=2; model_ring_emit;                          // player
 f_sx=150; f_sy=200; f_flip=0; f_cell=5; kit_feed;
 wr(16'h00b4, rsub_cur);
 repeat(5000) @(posedge clk);
 wd_quiet=1; wd_budget=20000; wait_drain; wd_quiet=0;
 b_tear=integ_bad; b_drained=wd_ok; b_oow=oow_writes;
 $display("B repro: drained=%0d tear=%0d oow_writes=%0d got_desc=%0d", wd_ok, integ_bad, oow_writes, got_desc);
 if(wd_ok && integ_bad==0 && oow_writes==0)
  $display("B NOTE: 未观测到撕裂/越界（罕见时序；C 段仍是硬判据）");

 // ============ C 段：同交错序列 + sp_flush 收口（hook 行为） ============
 do_reset; prog_cells;
 capture_on=1; good_mode=1; exp_on=1;
 f_sx=100; f_sy=100; f_flip=0; f_cell=0; f_tint=32'hffffffff; f_add=0; f_check=1; kit_feed;
 f_sx=200; f_sy=120; f_flip=0; f_cell=1; f_tint=32'hffffffff; f_add=0; kit_feed;
 emit_which=1; model_ring_emit;                          // hook 先收口 [b1,b2,pad,pad]
 f_sx=300; f_sy=140; f_cell=2; kit_feed;
 f_sx=400; f_sy=160; f_cell=3; kit_feed;
 f_sx=500; f_sy=180; f_flip=1; f_cell=4; kit_feed;
 emit_which=2; model_ring_emit;                          // hook 收口 [b3,b4,b5,pad]
 f_sx=150; f_sy=200; f_flip=0; f_cell=5; kit_feed;
 model_flush;                                            // 帧尾收口 [b6,pad,pad,pad]
 wr(16'h00b4, rsub_cur);
 wd_budget=400000; wait_stream; wait_drain;
 if(!wd_ok) begin errors=errors+1; $display("C WEDGE: queue not drained"); end
 if(integ_bad!=0) begin errors=errors+1; $display("C TEAR: %0d broken descriptors", integ_bad); end
 if(oow_writes!=0) begin errors=errors+1; $display("C OOW: %0d out-of-window writes", oow_writes); end
 if(got_desc*20 != exp_n) begin
  errors=errors+1; $display("C COUNT got_desc=%0d exp_words=%0d", got_desc, exp_n);
 end else begin
  for(i=0;i<exp_n;i=i+1) if(gotq[i]!==expq[i]) begin
   errors=errors+1;
   if(errors<20) $display("C WORD[%0d] got=%08x exp=%08x", i, gotq[i], expq[i]);
  end
 end

 if(errors==0) $display("TB_KITSP PASS (A+C 全对；B 复现 tear=%0d drained=%0d oow=%0d)", b_tear, b_drained, b_oow);
 else $display("TB_KITSP FAIL errors=%0d", errors);
 $finish;
end

initial begin
 #400000000;
 $display("TB_KITSP TIMEOUT errors=%0d state=%0d count=%0d", errors, dut_q.state, dut_q.count);
 $finish;
end
endmodule
