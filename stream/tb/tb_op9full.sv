// tb_op9full.sv — op9 满 FIFO 压力：16 条 op9 一次发布，验证 Q_SPDRAIN/sb_go
// 是否在 FIFO 满（count>=15）时活锁（引擎侧死锁无关：该场景下没有子描述符产出）。
`timescale 1ns/1ps
module tb_op9full;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;
localparam NW=32'h300000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction
reg [15:0] paddr=0; reg psel=0, penable=0, pwrite=0; reg [31:0] pwdata=0;
wire [31:0] prdata_q, prdata_sb; wire pready_q, pready_sb, pslv_q, pslv_sb, irq_q, sb_busy_w;
wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready=0;
wire [63:0] wdata; wire [7:0] wstrb; wire wlast, wvalid; reg wready=0;
reg [1:0] bresp=0; reg bvalid=0; wire bready=1;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready=0;
reg [63:0] rdata=0; reg [1:0] rresp=0; reg rlast=0, rvalid=0; wire rready;
wire [31:0] f_araddr; wire [7:0] f_arlen; wire [2:0] f_arsize; wire f_arvalid;
reg [127:0] f_rdata; reg [1:0] f_rresp; reg f_rlast=0, f_rvalid=0; wire f_rready;
wire m_fill; wire [31:0] m_fill_color; wire [15:0] perf_events;
wire sb_stb_we_w; wire [5:0] sb_stb_idx_w; wire [31:0] sb_stb_data_w; wire sb_go_w;
wire fe_we_w; wire [1:0] fe_slot_w; wire [31:0] fe_data_w; wire fe_kick_w;
reg [31:0] waddr_r; reg [8:0] wpx_left; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg rstate=0;
reg [31:0] f_addr_r; reg [2:0] f_beat; reg f_active=0; reg f_arready=0;

// 2px/拍读模型（与桥引擎侧契约一致）：一拍两字，跨 128 位行界(字对位 3)或末字单发
wire rd_pair = (raddr_r[3:2]!=2'd3) && (rcnt+8'd1 <= rlen_r);
always @(posedge clk) begin
 if(reset) begin wactive<=0; bvalid<=0; rstate<=0; rvalid<=0; f_active<=0; f_arready<=0; f_rvalid<=0; awready<=1; wready<=1; end
 else begin
  if(bvalid && bready) bvalid<=0;
  // permissive write slave: AW/W always accepted (宽度桥 AW/W 并发)，
  // awlen+1 拍后回 B；旧模型 wready 依赖 wactive 会与桥互等死锁（aw_blk 98% 假象）。
  if(awvalid && awready) begin waddr_r<=awaddr; wpx_left<={1'b0,awlen}+9'd1; wactive<=1; end
  if(wactive && wvalid && wready) begin
   mem[idx(waddr_r)]<=wdata;
   waddr_r<=waddr_r+4; wpx_left<=wpx_left-1;
   if(wlast) begin wactive<=0; bvalid<=1; end       // B 跟 WLAST（拍数不匹配是旧死锁根因）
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
  if(f_arvalid && f_arready) begin f_addr_r<=f_araddr; f_beat<=0; f_active<=1; f_arready<=0; end
  else if(!f_arready && !f_active) f_arready<=1;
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
blit_queue_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) dut_q(
 .clk(clk), .reset(reset), .ddr_ready(1'b1),
 .paddr(paddr), .psel(psel && paddr[15:8]!=8'h09), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata_q), .pready(pready_q), .pslverror(pslv_q), .irq(irq_q),
 .m_awaddr(awaddr), .m_awlen(awlen), .m_awvalid(awvalid), .m_awready(awready),
 .m_wdata(wdata), .m_wstrb(wstrb), .m_wlast(wlast), .m_wvalid(wvalid), .m_wready(wready),
 .m_bresp(bresp), .m_bvalid(bvalid), .m_bready(bready),
 .m_araddr(araddr), .m_arlen(arlen), .m_arvalid(arvalid), .m_arready(arready),
 .m_rdata(rdata), .m_rresp(rresp), .m_rlast(rlast), .m_rvalid(rvalid), .m_rready(rready),
 .f_araddr(f_araddr), .f_arlen(f_arlen), .f_arsize(f_arsize), .f_arvalid(f_arvalid), .f_arready(f_arready),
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
 .pwdata(pwdata), .prdata(prdata_sb), .pready(pready_sb), .pslverr(pslv_sb),
 .sb_stb_we(sb_stb_we_w), .sb_stb_idx(sb_stb_idx_w), .sb_stb_data(sb_stb_data_w),
 .sb_go(sb_go_w),
 .fe_we(fe_we_w), .fe_slot(fe_slot_w), .fe_data(fe_data_w), .fe_kick(fe_kick_w),
 .busy(sb_busy_w),
 .sp_push(1'b0), .sp_sx(32'd0), .sp_sy(32'd0), .sp_sc(32'd0), .sp_inv(32'd0),
 .sp_ang(10'd0), .sp_cell(5'd0), .sp_alpha(8'd0), .sp_ready()
);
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
integer fe_commits=0, sb_out=0, kick_cnt=0;
integer j, k;
reg [31:0] st;
integer max_count=0, qspdrain_cyc=0, sbhold_cyc=0;
always @(posedge clk) begin
 if(!reset) begin
  if(dut_sb.fe_we && dut_sb.fe_slot==2'd3) fe_commits=fe_commits+1;
  if(dut_q.fe_kick) kick_cnt=kick_cnt+1;
  if(sb_stb_we_w && sb_stb_idx_w==0) sb_out=sb_out+1;
  if(dut_q.count>max_count) max_count=dut_q.count;
  if(dut_q.state==3'd7) qspdrain_cyc=qspdrain_cyc+1;
  if(dut_sb.busy_r && dut_sb.phase==6'd42 && dut_sb.wcnt==0 && !sb_go_w) sbhold_cyc=sbhold_cyc+1;
 end
end
initial begin
 reset=1; repeat(20) @(posedge clk); reset=0; repeat(10) @(posedge clk);
 wr(16'h0054, 32'd1);
 for(j=0;j<4;j=j+1) begin
  wr(16'h0910, j[31:0]);
  wr(16'h0914, 32'h00361000 + j*32'h1000);
  wr(16'h0918, {16'd16,16'd16});
  wr(16'h091c, 32'd0);
 end
 wr(16'h0940, 32'h00100000);
 wr(16'h0944, 32'd14336);
 wr(16'h0948, 32'd128);
 wr(16'h094c, 32'd640<<16);
 for(j=0;j<32'h10000;j=j+4) mem[idx(32'h00361000+j)] = $random;
 // 20 条 op9 描述符，槽位 4KiB 稀疏；一次发布全部（f_tail=20）
 for(k=0;k<20;k=k+1) begin
  mem[idx(32'h00200000 + k*32'h1000)+0] = 32'd9;
  for(j=0;j<4;j=j+1) begin
   mem[idx(32'h00200000 + k*32'h1000)+1+4*j] = {16'd200, 16'(100+j*60)};
   mem[idx(32'h00200000 + k*32'h1000)+2+4*j] = 32'd65536;
   mem[idx(32'h00200000 + k*32'h1000)+3+4*j] = 32'd65536;
   mem[idx(32'h00200000 + k*32'h1000)+4+4*j] = (32'd255<<15) | ((j&31)<<10) | (32'd128 & 1023);
  end
 end
 wr(16'h00b0, 32'h00200000);
 wr(16'h00b4, 32'd20);
 repeat(400000) @(posedge clk);
 $display("STAT fe_commits=%0d kicks=%0d sb_out=%0d max_count=%0d qspdrain=%0d sbhold=%0d state=%0d count=%0d sb_busy=%0d fault=%b packing=%b sb_pending=%b child_mode=%b child_ret=%b sp_idle=%b",
   fe_commits, kick_cnt, sb_out, max_count, qspdrain_cyc, sbhold_cyc, dut_q.state, dut_q.count, sb_busy_w,
   dut_q.fault, dut_q.packing, dut_q.sb_pending, dut_q.child_mode, dut_q.child_ret, dut_q.sp_idle);
 $display("STAT first_error=%08x core_state=%0d w_state=%0d f_state=%0d", dut_q.first_error, dut_q.core.state, dut_q.core.w_state, dut_q.f_state);
 $display("STAT r_state=%0d bg_drained=%b pending_rows=%0d w_pend=%0d rd=%0d wr=%0d w_last=%b awvalid=%b awready=%b wvalid=%b bvalid=%b",
   dut_q.core.r_state, dut_q.core.bg_drained, dut_q.core.pending_rows, dut_q.core.w_pend,
   dut_q.core.rd_blocks, dut_q.core.wr_blocks, dut_q.core.w_last,
   dut_q.m_awvalid, awready, dut_q.m_wvalid, bvalid);
 if(dut_q.state!=0 || dut_q.count!=0 || sb_busy_w) begin
  $display("TB_OP9FULL WEDGE: not drained (state=%0d count=%0d sb_busy=%0d)", dut_q.state, dut_q.count, sb_busy_w);
  errors=errors+1;
 end
 if(dut_q.fault) begin
  $display("TB_OP9FULL WEDGE: queue fault (first_error=%08x)", dut_q.first_error);
  errors=errors+1;
 end
 if(fe_commits!=80 || sb_out!=80) begin
  $display("TB_OP9FULL WEDGE: feed=%0d/80 emitted=%0d/80", fe_commits, sb_out);
  errors=errors+1;
 end
 if(errors==0) $display("TB_OP9FULL PASS (sb_out=%0d, %0d batches drained, sbhold backpressure=%0d cycles)", sb_out, kick_cnt, sbhold_cyc);
 else $display("TB_OP9FULL FAIL errors=%0d", errors);
 $finish;
end
initial begin #20000000; $display("TB_OP9FULL TIMEOUT"); $finish; end
endmodule
