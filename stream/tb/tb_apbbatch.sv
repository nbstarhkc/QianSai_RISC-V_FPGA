// tb_apbbatch.sv — 最小台：APB 喂弹（0x20..0x30 逐颗 + 0x04 kick）+ 队列子描述符
// 旁路的组合。复现 tb_sbq 场景 1 的 "sprite_batch still busy" / "queue not draining"。
`timescale 1ns/1ps
module tb_apbbatch;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;
localparam NW=32'h300000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction
reg [15:0] paddr=0; reg psel=0, penable=0, pwrite=0; reg [31:0] pwdata=0;
wire [31:0] prdata_q, prdata_sb; wire pready_q, pready_sb, pslv_q, pslv_sb, irq_q, sb_busy_w;
wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready=1;
wire [63:0] wdata; wire [7:0] wstrb; wire wlast, wvalid; reg wready=1;
reg [1:0] bresp=0; reg bvalid=0; wire bready=1;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready=0;
reg [63:0] rdata=0; reg [1:0] rresp=0; reg rlast=0, rvalid=0; wire rready;
wire [31:0] f_araddr; wire [7:0] f_arlen; wire [2:0] f_arsize; wire f_arvalid;
reg [127:0] f_rdata; reg [1:0] f_rresp; reg f_rlast=0, f_rvalid=0; wire f_rready;
wire m_fill; wire [31:0] m_fill_color; wire [15:0] perf_events;
wire sb_stb_we_w; wire [5:0] sb_stb_idx_w; wire [31:0] sb_stb_data_w; wire sb_go_w;
wire fe_we_w; wire [1:0] fe_slot_w; wire [31:0] fe_data_w; wire fe_kick_w;
reg [31:0] waddr_r; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg rstate=0;
reg [31:0] f_addr_r; reg [2:0] f_beat; reg f_active=0; reg f_arready=0;

// 2px/拍读模型：一拍两字，跨 128 位行界(字对位 3)或末字单发
wire rd_pair = (raddr_r[3:2]!=2'd3) && (rcnt+8'd1 <= rlen_r);
always @(posedge clk) begin
 if(reset) begin wactive<=0; bvalid<=0; rstate<=0; rvalid<=0; f_active<=0; f_arready<=0; f_rvalid<=0; awready<=1; wready<=1; end
 else begin
  if(bvalid && bready) bvalid<=0;
  if(awvalid && awready) begin waddr_r<=awaddr; wactive<=1; end
  if(wactive && wvalid && wready) begin
   mem[idx(waddr_r)]<=wdata; waddr_r<=waddr_r+4;
   if(wlast) begin wactive<=0; bvalid<=1; end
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
integer i, j, guard;
reg [31:0] st;
integer R=12345, rnd_lo, rnd_hi;
function automatic integer rnd;
 integer v;
begin
 R = (R*1103515245 + 12345) & 32'h7fffffff;
 v = rnd_lo + (R % (rnd_hi-rnd_lo+1));
 rnd = v;
end
endfunction
integer cw_[0:7], ch_[0:7], ax_[0:7], ay_[0:7];
initial begin
 reset=1; repeat(20) @(posedge clk); reset=0; repeat(5) @(posedge clk);
 wr(16'h0054, 32'd1);
 for(j=0;j<8;j=j+1) begin
  rnd_lo=6; rnd_hi=64;  cw_[j]=rnd();
  rnd_lo=6; rnd_hi=64;  ch_[j]=rnd();
  rnd_lo=0; rnd_hi=cw_[j]-1; ax_[j]=rnd();
  rnd_lo=0; rnd_hi=ch_[j]-1; ay_[j]=rnd();
  wr(16'h0910, j[31:0]);
  wr(16'h0914, 32'h00361000 + j*32'h1000);
  wr(16'h0918, {ch_[j][15:0], cw_[j][15:0]});
  wr(16'h091c, {ay_[j][15:0], ax_[j][15:0]});
 end
 wr(16'h0940, 32'h00100000);
 wr(16'h0944, 32'd14336);
 wr(16'h0948, 32'd128);
 wr(16'h094c, 32'd640<<16);
 for(j=0;j<32'h10000;j=j+4) mem[idx(32'h00361000+j)] = $random;
 // 16 颗 sprite 走 APB（与 tb_sbq 的 push_sprite 相同节拍）
 for(i=0;i<16;i=i+1) begin
  begin : rp
   integer cx, cy, ang, cel, scf, inv;
   rnd_lo=-40; rnd_hi=680;  cx = rnd();
   rnd_lo=-40; rnd_hi=520;  cy = rnd();
   rnd_lo=0;   rnd_hi=1023; ang = rnd();
   rnd_lo=16384; rnd_hi=524287; scf = (i&1) ? rnd() : -rnd();
   inv = (32'd65536*32'd65536)/scf;
   rnd_lo=0; rnd_hi=7; cel = rnd();
   wr(16'h0920, {cy[15:0], cx[15:0]});
   wr(16'h0924, scf);
   wr(16'h0928, inv);
   wr(16'h092c, (32'd255<<15) | ((cel&31)<<10) | (ang & 1023));
   wr(16'h0930, 32'd1);
  end
 end
 wr(16'h0904, 32'd1);            // kick
 // 等 sprite_batch 忙完 + 队列排空
 guard=0; st=32'h40000000;
 while(st[30] && guard<400000) begin rd(16'h0908, st); guard=guard+1; end
 $display("APBB busy_poll=%0d st_sb=%08x", guard, st);
 if(st[30]) begin errors=errors+1; $display("TB_APBB FAIL: sprite_batch stuck busy (n_run=%0d rd_i=%0d phase=%0d wcnt=%0d sb_pending=%b)",
   dut_sb.n_run, dut_sb.rd_i, dut_sb.phase, dut_sb.wcnt, dut_q.sb_pending);
   $display("QFLAGS state=%0d child_mode=%b child_ret=%b packing=%b fault=%b count=%0d enabled=%b",
     dut_q.state, dut_q.child_mode, dut_q.child_ret, dut_q.packing, dut_q.fault, dut_q.count, dut_q.enabled);
   $display("CACHE state=%0d remaining=%0d burst=%0d index=%0d failed=%b rstate=%0d arvalid=%b arready=%b rvalid=%b rlast=%b",
     dut_q.core.texture_cache.state, dut_q.core.texture_cache.remaining, dut_q.core.texture_cache.burst,
     dut_q.core.texture_cache.index, dut_q.core.texture_cache.failed,
     rstate, dut_q.core.tex_arvalid, arready, rvalid, rlast); end
 guard=0; st=32'hffffffff;
 while(((st & 32'h1f)!=0 || (st & 32'h100)!=0) && guard<200000) begin rd(16'h0058, st); guard=guard+1; end
 $display("APBB drain_poll=%0d st_q=%08x", guard, st);
 if((st & 32'h1f)!=0 || (st & 32'h100)!=0) begin
  errors=errors+1;
  $display("TB_APBB FAIL: queue stuck state=%0d child_mode=%b child_ret=%b sb_pending=%b count=%0d fault=%b core_state=%0d",
   dut_q.state, dut_q.child_mode, dut_q.child_ret, dut_q.sb_pending, dut_q.count, dut_q.fault, dut_q.core.state);
 end
 if(errors==0) $display("TB_APBB PASS");
 $finish;
end
initial begin #200000000; $display("TB_APBB TIMEOUT"); $finish; end
endmodule
