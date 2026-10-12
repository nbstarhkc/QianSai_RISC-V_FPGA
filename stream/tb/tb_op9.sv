// tb_op9.sv — op9 环内喂弹结构验证（最小台，秒级仿真）。
`timescale 1ns/1ps
module tb_op9;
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
reg [31:0] rdata=0; reg [1:0] rresp=0; reg rlast=0, rvalid=0; wire rready;
wire [31:0] f_araddr; wire [7:0] f_arlen; wire [2:0] f_arsize; wire f_arvalid;
reg [127:0] f_rdata; reg [1:0] f_rresp; reg f_rlast=0, f_rvalid=0; wire f_rready;
wire m_fill; wire [31:0] m_fill_color; wire [15:0] perf_events;
wire sb_stb_we_w; wire [5:0] sb_stb_idx_w; wire [31:0] sb_stb_data_w; wire sb_go_w;
wire fe_we_w; wire [1:0] fe_slot_w; wire [31:0] fe_data_w; wire fe_kick_w;
reg [31:0] waddr_r; reg [8:0] wpx_left; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg rstate=0;
reg [31:0] f_addr_r; reg [2:0] f_beat; reg f_active=0; reg f_arready=0;
always @(posedge clk) begin
 if(reset) begin wactive<=0; bvalid<=0; rstate<=0; rvalid<=0; f_active<=0; f_arready<=0; f_rvalid<=0; awready<=1; wready<=1; end
 else begin
  if(bvalid && bready) bvalid<=0;
  if(awvalid && awready) begin waddr_r<=awaddr; wpx_left<={1'b0,awlen}+9'd1; wactive<=1; end
  if(wactive && wvalid && wready) begin
   mem[idx(waddr_r)]<=wdata;
   waddr_r<=waddr_r+4; wpx_left<=wpx_left-1;
   if(wlast) begin wactive<=0; bvalid<=1; end
  end
  if(rstate==0) begin
   if(arvalid && arready) begin raddr_r<=araddr; rlen_r<=arlen; rcnt<=0; rstate<=1; arready<=0; end
   else if(!arready) arready<=1;
  end else begin
   if(!rvalid) begin rvalid<=1; rdata<=mem[idx(raddr_r)]; rresp<=0; rlast<=(rcnt==rlen_r); end
   else if(rvalid && rready) begin
    rvalid<=0; raddr_r<=raddr_r+4;
    if(rcnt==rlen_r) rstate<=0; else rcnt<=rcnt+1;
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
integer cap_n=0, saw_spfeed=0, fe_commits=0, saw_kick=0;
reg [31:0] cap_w, cap_h;
always @(posedge clk) begin
 if(!reset) begin
  if(dut_q.state==3'd6) saw_spfeed=1;
  if(dut_q.fe_kick) saw_kick=1;
  if(dut_sb.fe_we && dut_sb.fe_slot==2'd3) fe_commits=fe_commits+1;
  if(dut_q.state==3'd1) begin
   if(dut_q.index==5'd3) cap_w=dut_q.cmd_word;
   if(dut_q.index==5'd4) begin
    cap_h=dut_q.cmd_word;
    cap_n=cap_n+1;
    if(dut_q.cmd_word==0 || dut_q.cmd_word>480) begin
     errors=errors+1; $display("BAD h=%0d at desc#%0d", dut_q.fifo_read, cap_n-1);
    end
   end
  end
 end
end
reg [31:0] st;
integer j;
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
 begin
  reg [31:0] ob;
  ob = 32'h00200000;
  mem[idx(ob)+0] = 32'd9;
  for(j=0;j<4;j=j+1) begin
   mem[idx(ob)+1+4*j] = {16'd200, 16'(100+j*60)};
   mem[idx(ob)+2+4*j] = 32'd65536;
   mem[idx(ob)+3+4*j] = 32'd65536;
   mem[idx(ob)+4+4*j] = (32'd255<<15) | ((j&31)<<10) | (32'd128 & 1023);
  end
  wr(16'h00b0, ob);
 end
 wr(16'h00b4, 32'd1);
 begin : dbg
  integer d3, e, s;
  reg [31:0] ev [0:13];
  reg [31:0] sth [0:7];
  reg [31:0] rsth [0:7];
  reg [31:0] wsth [0:7];
  reg [31:0] busy_cyc;
  begin
   for(e=0;e<14;e=e+1) ev[e]=0;
   for(s=0;s<8;s=s+1) begin sth[s]=0; rsth[s]=0; wsth[s]=0; end
  end
  busy_cyc=0;
  for(d3=0;d3<40000;d3=d3+1) begin
    @(posedge clk);
    sth[dut_q.core.state] = sth[dut_q.core.state] + 1;
    rsth[dut_q.core.r_state] = rsth[dut_q.core.r_state] + 1;
    wsth[dut_q.core.w_state] = wsth[dut_q.core.w_state] + 1;
    for(e=0;e<14;e=e+1) if(dut_q.core.perf_events[e]) ev[e] = ev[e] + 1;
    if(dut_q.core.busy) busy_cyc = busy_cyc + 1;
  end
  $display("BK total_cycles=%0d busy=%0d", 40000, busy_cyc);
  $display("EV busy_w=%0d samp_wait=%0d cache_load=%0d r_wait=%0d r_data=%0d ar_blk=%0d w_blk=%0d w_beat=%0d wait_b=%0d aw_blk=%0d run_wpend=%0d samp_feed=%0d ar_ok=%0d aw_ok=%0d",
    ev[0],ev[1],ev[2],ev[3],ev[4],ev[5],ev[6],ev[7],ev[8],ev[9],ev[10],ev[11],ev[12],ev[13]);
  $display("STH st0=%0d st1=%0d st2=%0d st3=%0d st4=%0d st5=%0d st6=%0d st7=%0d",
    sth[0],sth[1],sth[2],sth[3],sth[4],sth[5],sth[6],sth[7]);
  $display("RSTH r0=%0d r1=%0d r2=%0d r3=%0d r4=%0d r5=%0d r6=%0d r7=%0d",
    rsth[0],rsth[1],rsth[2],rsth[3],rsth[4],rsth[5],rsth[6],rsth[7]);
  $display("WSTH w0=%0d w1=%0d w2=%0d w3=%0d w4=%0d w5=%0d w6=%0d w7=%0d",
    wsth[0],wsth[1],wsth[2],wsth[3],wsth[4],wsth[5],wsth[6],wsth[7]);
 end
 st=32'hffffffff; j=0;
 while(((st & 32'h1f)!=0 || (st & 32'h100)!=0) && j<20000) begin rd(16'h0058, st); j=j+1; end
 repeat(50) @(posedge clk);
 if(!saw_spfeed) begin errors=errors+1; $display("MISS Q_SPFEED"); end
 if(!saw_kick) begin errors=errors+1; $display("MISS fe_kick"); end
 if(fe_commits!=4) begin errors=errors+1; $display("MISS fe commits=%0d", fe_commits); end
 if(cap_n!=4) begin errors=errors+1; $display("MISS descriptors=%0d", cap_n); end
 if(errors==0) $display("TB_OP9 PASS (%0d descriptors, spfeed seen)", cap_n);
 else $display("TB_OP9 FAIL errors=%0d", errors);
 $finish;
end
initial begin #20000000; $display("TB_OP9 TIMEOUT"); $finish; end
endmodule
