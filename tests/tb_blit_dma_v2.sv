`timescale 1ns/1ps
// blit_dma_v2 unit test: APB command interface, AXI4 INCR slave, rect ops 1..6,
// the affine op 7 and the DDR descriptor queue (desc_base/desc_count/doorbell).
//
// The queue is the part v1 never had, and it is the part whose handshake
// (desc_done) the board firmware polls - so this test drives exactly that:
// three descriptors (solid, copy, affine blend) through a single doorbell and
// then checks both the counters and the resulting pixels.
module tb_blit_dma_v2;
 reg clk=0, reset=1;
 always #5 clk=~clk;

 // ---- APB ----
 reg [15:0] paddr=0;
 reg psel=0, penable=0, pwrite=0;
 reg [31:0] pwdata=0;
 wire [31:0] prdata;
 wire pready, pslverror, irq;

 // ---- AXI4 (DUT is master, testbench is slave) ----
 wire [31:0] m_awaddr; wire [7:0] m_awlen; wire m_awvalid;
 wire [31:0] m_wdata;  wire [3:0] m_wstrb; wire m_wlast, m_wvalid;
 wire [31:0] m_araddr; wire [7:0] m_arlen; wire m_arvalid;
 wire m_bready, m_rready;
 reg  [31:0] rdata_s;
 reg  [1:0]  rresp_s;
 reg         rlast_s, rvalid_s;
 reg  [1:0]  bresp_s;
 reg         bvalid_s;
 reg  awready_s, wready_s, arready_s;

 blit_dma_v2 dut(
  .clk(clk),.reset(reset),.ddr_ready(1'b1),
  .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
  .prdata(prdata),.pready(pready),.pslverror(pslverror),.irq(irq),
  .m_awaddr(m_awaddr),.m_awlen(m_awlen),.m_awvalid(m_awvalid),.m_awready(awready_s),
  .m_wdata(m_wdata),.m_wstrb(m_wstrb),.m_wlast(m_wlast),.m_wvalid(m_wvalid),.m_wready(wready_s),
  .m_bresp(bresp_s),.m_bvalid(bvalid_s),.m_bready(m_bready),
  .m_araddr(m_araddr),.m_arlen(m_arlen),.m_arvalid(m_arvalid),.m_arready(arready_s),
  .m_rdata(rdata_s),.m_rresp(rresp_s),.m_rlast(rlast_s),.m_rvalid(rvalid_s),.m_rready(m_rready)
 );

 // ---- AXI slave memory model (associative, window 0x00100000..0x00ffffff) ----
 reg [31:0] mem [int];
 function int widx(input [31:0] a); widx = (a - 32'h00100000) >> 2; endfunction
 function [31:0] getw(input [31:0] a); int i; begin i=widx(a); getw = mem.exists(i) ? mem[i] : 32'h0; end endfunction
 task poke(input [31:0] a, input [31:0] d); begin mem[widx(a)] = d; end endtask
 task write_word(input [31:0] a, input [31:0] d, input [3:0] strb);
  reg [31:0] cur; int i;
  begin
   i=widx(a); cur = mem.exists(i) ? mem[i] : 32'h0;
   if(strb[0]) cur[7:0]=d[7:0];
   if(strb[1]) cur[15:8]=d[15:8];
   if(strb[2]) cur[23:16]=d[23:16];
   if(strb[3]) cur[31:24]=d[31:24];
   mem[i]=cur;
  end
 endtask

 reg [31:0] waddr, raddr;
 reg [7:0] wlen, wcount, rlen, rcount;
 reg aw_cap=0, ar_cap=0, rlast_r=0;
 reg [31:0] rdata_r;
 reg DBG = 1'b0;                   // trace the AW/B handshakes during one test
 // AW FIFO (2 deep) + a W channel that feeds the head entry. A real DDR port
 // accepts a write address as soon as it has room, which is exactly how a master
 // that leaves AWVALID high across its own burst gets a phantom second burst and
 // wedges the port. A 1-deep model that only accepts AW while idle hides that.
 reg [31:0] awq_addr [0:3];        // 2-bit pointers index these; depth is 2 (awq_cnt)
 reg [7:0]  awq_len  [0:3];
 reg [1:0]  awq_wr=0, awq_rd=0, awq_cnt=0;
 reg [1:0]  awq_cnt_n;
 integer aw_hs=0, b_hs=0;          // AW handshakes vs B responses: must match
 integer ar_hs=0;                  // AR handshakes (used to prove write-only affine)
 integer bus_cycle=0;
 integer overlap_cycles=0;
 always @(posedge clk)
  if(dut.pf_state!=0 && dut.aff_state==5) overlap_cycles<=overlap_cycles+1;
 wire stalls = $test$plusargs("STALL");
 always @(posedge clk) bus_cycle<=bus_cycle+1;
 assign awready_s = (awq_cnt < 2) && (!stalls || bus_cycle%5!=0);
 assign wready_s  = (awq_cnt > 0) && (!stalls || bus_cycle%3!=0);
 always @* begin
  awq_cnt_n = awq_cnt;
  if(awready_s && m_awvalid) awq_cnt_n = awq_cnt_n + 2'd1;
  if(wready_s && m_wvalid && (wcount==awq_len[awq_rd])) awq_cnt_n = awq_cnt_n - 2'd1;
 end
 localparam ARQ=4, RD_LAT=6;
 reg [31:0] q_addr [0:ARQ-1];
 reg [7:0]  q_len  [0:ARQ-1];
 reg [15:0] q_rdy  [0:ARQ-1];
 reg [2:0] q_cnt=0;
 reg [15:0] now=0;
 reg        rd_active=0;
 assign arready_s = (q_cnt < ARQ) && (!stalls || bus_cycle%7!=0);

 always @(posedge clk) begin
  if(reset) begin
   aw_cap<=0; wcount<=0; ar_cap<=0; rcount<=0;
   bvalid_s<=0; rvalid_s<=0; rlast_r<=0; rdata_r<=0;
   bresp_s<=0; rresp_s<=0; q_cnt<=0; rd_active<=0; now<=0;
   awq_wr<=0; awq_rd<=0; awq_cnt<=0; aw_hs<=0; b_hs<=0; ar_hs<=0;
  end else begin
   if(bvalid_s && m_bready) begin bvalid_s<=0; b_hs<=b_hs+1; end
   if(rvalid_s && m_rready) rvalid_s<=0;

   if(awready_s && m_awvalid) begin
    awq_addr[awq_wr]<=m_awaddr; awq_len[awq_wr]<=m_awlen;
    awq_wr<=awq_wr+2'd1; aw_hs<=aw_hs+1;
    if(DBG) $display("TB %0t AW hs addr=%h len=%0d cnt=%0d",$time,m_awaddr,m_awlen,awq_cnt);
   end
   if(wready_s && m_wvalid) begin
    write_word(awq_addr[awq_rd] + wcount*4, m_wdata, m_wstrb);
    if(DBG) $display("TB %0t  beat %0d/%0d strb=%h cnt=%0d rd=%0d",$time,wcount,awq_len[awq_rd],m_wstrb,awq_cnt,awq_rd);
    if(wcount==awq_len[awq_rd]) begin
     awq_rd<=awq_rd+2'd1; wcount<=0; bvalid_s<=1;
     if(DBG) $display("TB %0t last beat of burst (len=%0d), B raised dst=%h",$time,awq_len[awq_rd],awq_addr[awq_rd]);
    end else wcount<=wcount+1;
   end
   awq_cnt<=awq_cnt_n;

   now <= now + 16'd1;
   if(arready_s && m_arvalid) begin
    ar_hs<=ar_hs+1;
    if(DBG) $display("TB AR#%0d t=%0t addr=%h len=%0d",ar_hs,$time,m_araddr,m_arlen);
    q_addr[q_cnt[1:0]]<=m_araddr; q_len[q_cnt[1:0]]<=m_arlen;
    q_rdy [q_cnt[1:0]]<=now + RD_LAT[15:0];
    q_cnt<=q_cnt+1;
   end
   if(!rd_active && q_cnt>0 && q_rdy[0]<=now) begin
    raddr<=q_addr[0]; rlen<=q_len[0]; rcount<=0; rd_active<=1;
    q_addr[0]<=q_addr[1]; q_addr[1]<=q_addr[2]; q_addr[2]<=q_addr[3];
    q_len[0]<=q_len[1]; q_len[1]<=q_len[2]; q_len[2]<=q_len[3];
    q_rdy[0]<=q_rdy[1]; q_rdy[1]<=q_rdy[2]; q_rdy[2]<=q_rdy[3];
    q_cnt<=q_cnt-1;
   end
   if(rd_active) begin
    if(!rvalid_s) begin
     rdata_r <= getw(raddr + rcount*4);
     rlast_r <= (rcount==rlen);
     rvalid_s<=1;
    end else if(m_rready) begin
     if(rcount==rlen) begin rd_active<=0; rvalid_s<=0; end
     else begin
      rcount<=rcount+1;
      rdata_r <= getw(raddr + (rcount+1)*4);
      rlast_r <= ((rcount+1)==rlen);
     end
    end
   end
  end
 end
 assign rdata_s=rdata_r;
 assign rlast_s=rlast_r;

 // ---- APB helpers ----
 task apb_write(input [15:0] a, input [31:0] d);
  begin
   @(negedge clk); paddr=a; pwdata=d; psel=1; pwrite=1; penable=0;
   @(negedge clk); penable=1;
   #1 if(pslverror) $fatal(1,"APB write rejected addr=%h",a);
   @(posedge clk);
   @(negedge clk); psel=0; penable=0; pwrite=0;
  end
 endtask
 task apb_read(input [15:0] a, output [31:0] d);
  begin
   @(negedge clk); paddr=a; psel=1; pwrite=0; penable=0;
   @(negedge clk); penable=1;
   #1 d=prdata;
   @(negedge clk); psel=0; penable=0;
  end
 endtask

 reg [31:0] id, status, ec, val, done_cnt, idx_cnt, px_cnt, cy_cnt;
 integer fails = 0;
 integer guard;
 integer ar0, arA, arB;

 task dump_state(input [255:0] tag);
  begin
   $display("  [%0s] state=%0d r_state=%0d w_state=%0d aff_state=%0d in_queue=%0d active_rect=%0d desc_done=%0d desc_idx=%0d err=%0d ec=%0d r_fatal=%0d | arvalid=%0d arready=%0d rvalid=%0d rready=%0d rlast=%0d awvalid=%0d awready=%0d wvalid=%0d wready=%0d bvalid=%0d",
     tag,dut.state,dut.r_state,dut.w_state,dut.aff_state,dut.in_queue,dut.active_rect,
     dut.desc_done,dut.desc_idx,dut.error,dut.error_code,dut.r_fatal,
     m_arvalid,arready_s,rvalid_s,m_rready,rlast_s,m_awvalid,awready_s,m_wvalid,wready_s,bvalid_s);
   $display("        w_index=%0d w_beats=%0d w_dst=%h w_buf=%0d b_beats=%0d/%0d b_valid=%0d%0d b_busy=%0d%0d b_dst=%h/%h",
     dut.w_index,dut.w_beats,dut.w_dst,dut.w_buf,dut.b_beats[0],dut.b_beats[1],
     dut.b_valid[0],dut.b_valid[1],dut.b_busy[0],dut.b_busy[1],dut.b_dst[0],dut.b_dst[1]);
   $display("        r_beats=%0d r_index=%0d r_remaining=%0d r_rows=%0d r_buf=%0d r_dst=%h r_src=%h chunk=%0d awlen=%0d oplast=%0d",
     dut.r_beats,dut.r_index,dut.r_remaining,dut.r_rows,dut.r_buf,dut.r_dst,dut.r_src,dut.chunk,m_awlen,dut.op_out_last);
   $display("        a_y=%0d a_col=%0d a_cbeats=%0d a_bin=%0d a_sidx=%0d a_dst=%h lastcw=%0d lastrw=%0d cfg_w=%0d cfg_h=%0d",
     dut.a_y,dut.a_col,dut.a_cbeats,dut.a_bin,dut.a_sidx,dut.a_dst,
     dut.a_last_chunk_w,dut.a_last_row_w,dut.cfg_width,dut.cfg_height);
  end
 endtask

 // 单发（寄存器立即模式）：写配置 -> control bit0 -> 等 done
 task do_cmd(input [31:0] op, src, dst, w, h, ss, ds, color, alpha, [31:0] arg1,
             [31:0] m00, m01, m10, m11, u0, v0, sw, sh, afop);
  begin
   apb_write(16'h08,32'd2);
   apb_write(16'h0c,op);
   apb_write(16'h10,src);  apb_write(16'h14,dst);
   apb_write(16'h18,w);    apb_write(16'h1c,h);
   apb_write(16'h20,ss);   apb_write(16'h24,ds);
   apb_write(16'h28,color);
   apb_write(16'h40,arg1);
   apb_write(16'h44,alpha);
   apb_write(16'h48,m00);  apb_write(16'h4c,m01);
   apb_write(16'h50,m10);  apb_write(16'h54,m11);
   apb_write(16'h58,u0);   apb_write(16'h5c,v0);
   apb_write(16'h60,sw);   apb_write(16'h64,sh);
   apb_write(16'h68,afop);
   apb_write(16'h08,32'd1);
   guard=0;
   for(;;) begin
    apb_read(16'h04,status);
    if(status[1]||status[2]) break;
    guard=guard+1;
    if(guard>400000) begin dump_state("single timeout"); $fatal(1,"single timeout"); end
   end
  end
 endtask

 task desc_word(input [31:0] base, input int i, input int w, input [31:0] v);
  begin poke(base + i*80 + w*4, v); end
 endtask

 // 单发 + flags（bit0 = affine 源 wrap，bit1 = key 只写）；flags 必须先写
 task do_cmd_f(input [31:0] op, src, dst, w, h, ss, ds, color, alpha, [31:0] arg1,
             [31:0] m00, m01, m10, m11, u0, v0, sw, sh, afop, [31:0] flags);
  begin
   apb_write(16'h7c,flags);
   do_cmd(op,src,dst,w,h,ss,ds,color,alpha,arg1,m00,m01,m10,m11,u0,v0,sw,sh,afop);
  end
 endtask

 initial begin
  // ---------------- power-up ----------------
  reset=1;
  repeat(10) @(posedge clk);
  reset=0;
  repeat(5) @(posedge clk);

  apb_read(16'h00,id);
  if(id!==32'h424c5432) begin $display("FAIL id=%h (want 424c5432)",id); fails=fails+1; end
  else $display("PASS id=BLT2");

  // idle: no bus request may be outstanding
  apb_read(16'h04,status);
  if(status[0]!==1'b0) begin $display("FAIL busy at idle st=%h",status); fails=fails+1; end
  else $display("PASS idle st=%h",status);

  // ---------------- single rect (op1 solid) ----------------
  do_cmd(32'd1,0,32'h00100000,8,8,8*4,8*4,32'hff112233,255,0,0,0,0,0,0,0,0,0,0);
  apb_read(16'h34,ec); apb_read(16'h30,px_cnt);
  if(ec!==0) begin $display("FAIL single rect ec=%0d",ec); fails=fails+1; end
  else if(px_cnt!==64) begin $display("FAIL single rect px=%0d (want 64)",px_cnt); fails=fails+1; end
  else $display("PASS single rect px=%0d",px_cnt);
  if(getw(32'h00100000)!==32'hff112233) begin
   $display("FAIL single rect pixel=%h",getw(32'h00100000)); fails=fails+1;
  end else $display("PASS single rect pixel");

  // ---------------- single affine (op7, 2x upscale, blend) ----------------
  // 8x8 source of 0xff808080 at 0x00110000; dst 16x16 at 0x00100100.
  for(guard=0;guard<64;guard=guard+1) poke(32'h00110000+guard*4, 32'hff808080);
  apb_write(16'h08,32'd2);
  do_cmd(32'd7,32'h00110000,32'h00100100,16,16,8*4,16*4,0,255,0,
         32'h00010000,32'd0,32'd0,32'h00010000,32'd0,32'd0,8,8,3);
  apb_read(16'h34,ec); apb_read(16'h30,px_cnt);
  if(ec!==0) begin $display("FAIL single affine ec=%0d",ec); fails=fails+1; end
  else if(px_cnt!==256) begin $display("FAIL single affine px=%0d (want 256)",px_cnt); fails=fails+1; end
  else $display("PASS single affine px=%0d",px_cnt);

  // ---------------- affine wrap (tiled plane) ----------------
  // 4x4 tile whose texel value encodes its own coordinate: 0xff000000|(y<<8)|x.
  // dst 16x16 with m00=m11=1.0 makes the tile repeat 4x4 times, so every dst
  // pixel must come from (x&3, y&3) - including the negative-u start below,
  // which is the case that proves the mask is a real modulo.
  for(guard=0;guard<16;guard=guard+1)
   poke(32'h00120000+guard*4, 32'hff000000 | ((guard/4)<<8) | (guard%4));
  do_cmd_f(32'd7,32'h00120000,32'h00100500,16,16,4*4,16*4,0,255,0,
           32'h00010000,32'd0,32'd0,32'h00010000,32'd0,32'd0,4,4,3, 32'd1);
  apb_read(16'h34,ec);
  if(ec!==0) begin $display("FAIL affine wrap ec=%0d",ec); fails=fails+1; end
  else if(getw(32'h00100500+5*64+6*4)!==32'hff000102) begin
   $display("FAIL affine wrap dst(6,5)=%h (want ff000102)",getw(32'h00100500+5*64+6*4));
   fails=fails+1;
  end else if(getw(32'h00100500+15*64+15*4)!==32'hff000303) begin
   $display("FAIL affine wrap dst(15,15)=%h (want ff000303)",getw(32'h00100500+15*64+15*4));
   fails=fails+1;
  end else $display("PASS affine wrap (tile repeats, in-range)");
  // negative source start: u0 = -2 => dst x=0 samples texel (0-2)&3 = 2
  do_cmd_f(32'd7,32'h00120000,32'h00100600,16,16,4*4,16*4,0,255,0,
           32'h00010000,32'd0,32'd0,32'h00010000,32'hfffe0000,32'd0,4,4,3, 32'd1);
  if(getw(32'h00100600+0*64+0*4)!==32'hff000002) begin
   $display("FAIL affine wrap neg dst(0,0)=%h (want ff000002)",getw(32'h00100600));
   fails=fails+1;
  end else $display("PASS affine wrap (negative u wraps as modulo)");

  // ---------------- affine wrap + flags bit1 = keyed write-only ----------------
  // Tile background texels equal cfg_key are skipped, others written verbatim, and
  // the destination is never read. Staging issues one AR per source row (sh=4 -> 4);
  // a blend run of the same shape additionally reads the dst (8 chunks -> +8 ARs).
  ar0 = ar_hs;
  DBG = 1'b1;
  for(guard=0;guard<16;guard=guard+1)
   poke(32'h00130000+guard*4, 32'hff000000 | ((guard/4)<<8) | (guard%4));
  poke(32'h00130000 + (2*4+1)*4, 32'hff123456);      // texel (1,2) == key
  for(guard=0;guard<64;guard=guard+1) poke(32'h00100700+guard*4, 32'hffdeadbe);
  for(guard=0;guard<64;guard=guard+1) poke(32'h00100900+guard*4, 32'hffdeadbe);
  do_cmd_f(32'd7,32'h00130000,32'h00100700,8,8,4*4,8*4,0,255,32'hff123456,
           32'h00010000,32'd0,32'd0,32'h00010000,32'd0,32'd0,4,4,3, 32'd1);
  arA = ar_hs;
  do_cmd_f(32'd7,32'h00130000,32'h00100900,8,8,4*4,8*4,0,255,32'hff123456,
           32'h00010000,32'd0,32'd0,32'h00010000,32'd0,32'd0,4,4,3, 32'd3);
  arB = ar_hs;
  DBG = 1'b0;
  apb_read(16'h34,ec);
  if(ec!==0) begin $display("FAIL affine wrap+opq ec=%0d",ec); fails=fails+1; end
  else if(getw(32'h00100900+2*32+3*4)!==32'hff000203) begin
   $display("FAIL affine wrap+opq dst(3,2)=%h (want ff000203)",getw(32'h00100900+2*32+3*4));
   fails=fails+1;
  end else if(getw(32'h00100900+2*32+1*4)!==32'hffdeadbe) begin
   $display("FAIL affine wrap+opq key texel leaked dst(1,2)=%h (want ffdeadbe)",
            getw(32'h00100900+2*32+1*4)); fails=fails+1;
  end else if(arA-ar0!==12) begin
   $display("FAIL affine wrap blend AR=%0d (want 12 = 4 stage + 8 dst)",arA-ar0); fails=fails+1;
  end else if(arB-arA!==4) begin
   $display("FAIL affine wrap+opq AR=%0d (want 4 = stage only, no dst read)",arB-arA); fails=fails+1;
  end else $display("PASS affine wrap + keyed write-only (12 -> 4 AR, key skipped)");

  // ---------------- affine afop=6 = MAX (lighten): 不溢出 ----------------
  // dst=0xFF202020(32) 与 src 0xFF808080(alpha 128) 的贡献 128 -> max = 128
  // dst=0xFFF0F0F0(240) -> max 保持 240（加算会变 255）
  for(guard=0;guard<64;guard=guard+1) poke(32'h00150000+guard*4, 32'hff808080);
  for(guard=0;guard<64;guard=guard+1) poke(32'h00100d00+guard*4, 32'hff202020);
  do_cmd_f(32'd7,32'h00150000,32'h00100d00,8,8,8*4,8*4,0,255,0,
           32'h00010000,32'd0,32'd0,32'h00010000,32'd0,32'd0,8,8,6, 32'd0);
  apb_read(16'h34,ec);
  if(ec!==0) begin $display("FAIL affine max ec=%0d",ec); fails=fails+1; end
  else if(getw(32'h00100d00)!==32'hff808080) begin
   $display("FAIL affine max dst=%h (want ff808080)",getw(32'h00100d00)); fails=fails+1;
  end else begin
   for(guard=0;guard<64;guard=guard+1) poke(32'h00100e00+guard*4, 32'hfff0f0f0);
   do_cmd_f(32'd7,32'h00150000,32'h00100e00,8,8,8*4,8*4,0,255,0,
            32'h00010000,32'd0,32'd0,32'h00010000,32'd0,32'd0,8,8,6, 32'd0);
   if(getw(32'h00100e00)!==32'hfff0f0f0) begin
    $display("FAIL affine max dst=%h (want fff0f0f0: max 不能把亮底叠成 255)",getw(32'h00100e00)); fails=fails+1;
   end else $display("PASS affine afop=6 MAX (亮底不溢出/暗底取大)");
  end

  // ---------------- affine wrap with sw=64 (7-bit width trap) ----------------
  // 64[5:0]==0, so a 6-bit slice of cfg_sw made sw_pow2 false (dims_aff_ok -> error 1)
  // and collapsed the wrapped row stride to 0. 64x32 tile, dst 8x8 identity: dst(5,3)
  // must sample tile(5,3) - a collapsed stride would give tile(5,0).
  for(guard=0;guard<64*32;guard=guard+1)
   poke(32'h00140000+guard*4, 32'hff000000 | (((guard/64)&31)<<8) | (guard%64));
  for(guard=0;guard<64;guard=guard+1) poke(32'h00100b00+guard*4, 32'hffc0c0c0);
  do_cmd_f(32'd7,32'h00140000,32'h00100b00,8,8,64*4,8*4,0,255,0,
           32'h00010000,32'd0,32'd0,32'h00010000,32'd0,32'd0,64,32,3, 32'd1);
  apb_read(16'h34,ec);
  if(ec!==0) begin $display("FAIL affine wrap64 ec=%0d",ec); fails=fails+1; end
  else if(getw(32'h00100b00+3*32+5*4)!==32'hff000305) begin
   $display("FAIL affine wrap64 dst(5,3)=%h (want ff000305: row stride must be 64)",
            getw(32'h00100b00+3*32+5*4)); fails=fails+1;
  end else $display("PASS affine wrap64 (sw=64 pow2 + row stride)");

  // A non-periodic 64-wide tile detects restarting u at each 32-pixel chunk.
  do_cmd_f(7,32'h00140000,32'h00150000,80,2,256,320,0,255,0,
           32'h10000,0,0,32'h10000,0,0,64,32,3,1);
  for(int yy=0;yy<2;yy++) for(int xx=0;xx<80;xx++) begin
   if(getw(32'h00150000+yy*320+xx*4)!==(32'hff000000 | (yy<<8) | (xx%64)))
    $fatal(1,"affine chunk continuity x=%0d y=%0d actual=%h",xx,yy,getw(32'h00150000+yy*320+xx*4));
  end
  $display("PASS affine multi-chunk continuity");

  // ---------------- queue: 3 descriptors, one doorbell ----------------
  // 0: solid 8x8 at 0x00100200  1: copy 8x8 0x00110000->0x00100300 2: affine 8x8 -> 0x00100400
  for(guard=0;guard<64;guard=guard+1) poke(32'h00110000+guard*4, 32'hff40c0ff);
  desc_word(32'h00360000,0,0,32'd1);          // op
  desc_word(32'h00360000,0,2,32'h00100200);   // dst
  desc_word(32'h00360000,0,3,32'd8); desc_word(32'h00360000,0,4,32'd8);
  desc_word(32'h00360000,0,6,32'd32);         // ds
  desc_word(32'h00360000,0,7,32'hff0a0b0c);   // color
  desc_word(32'h00360000,0,9,32'd255);
  desc_word(32'h00360000,1,0,32'd2);          // op copy
  desc_word(32'h00360000,1,1,32'h00110000);   // src
  desc_word(32'h00360000,1,2,32'h00100300);   // dst
  desc_word(32'h00360000,1,3,32'd8); desc_word(32'h00360000,1,4,32'd8);
  desc_word(32'h00360000,1,5,32'd32); desc_word(32'h00360000,1,6,32'd32);
  desc_word(32'h00360000,2,0,32'd7);          // op affine
  desc_word(32'h00360000,2,1,32'h00110000);   // src
  desc_word(32'h00360000,2,2,32'h00100400);   // dst
  desc_word(32'h00360000,2,3,32'd8); desc_word(32'h00360000,2,4,32'd8);
  desc_word(32'h00360000,2,5,32'd32); desc_word(32'h00360000,2,6,32'd32);
  desc_word(32'h00360000,2,10,32'h00010000);  // m00
  desc_word(32'h00360000,2,13,32'h00010000);  // m11
  desc_word(32'h00360000,2,16,32'd8); desc_word(32'h00360000,2,17,32'd8);
  desc_word(32'h00360000,2,18,32'd3);         // afop blend
  desc_word(32'h00360000,2,9,32'd255);

  apb_write(16'h6c,32'h00360000);             // desc_base
  apb_write(16'h70,32'd3);                    // desc_count
  @(posedge clk);
  apb_write(16'h08,32'd4);                    // doorbell
  // 门铃后立刻改写 desc_count/desc_base（模拟 CPU 去准备下一帧的双环）：
  // 引擎必须只跑本批锁存的 3 条，否则就是没锁存 -> 这条用例会挂/计数错。
  apb_write(16'h70,32'd99);
  apb_write(16'h6c,32'h00370000);

  guard=0;
  for(;;) begin
   apb_read(16'h74,done_cnt);
   if(done_cnt>=3) break;   // 等本批 3 条
   guard=guard+1;
   if(guard>400000) begin
    apb_read(16'h78,idx_cnt); apb_read(16'h34,ec);
    $display("FAIL queue timeout desc_done=%0d desc_idx=%0d ec=%0d",done_cnt,idx_cnt,ec);
    dump_state("queue timeout");
    fails=fails+1;
    break;
   end
  end
  if(guard<=400000) begin
   apb_read(16'h78,idx_cnt); apb_read(16'h34,ec); apb_read(16'h30,px_cnt); apb_read(16'h2c,cy_cnt);
   $display("queue done: desc_done=%0d desc_idx=%0d ec=%0d px=%0d cy=%0d",
            done_cnt,idx_cnt,ec,px_cnt,cy_cnt);
   if(done_cnt!==3) begin $display("FAIL queue desc_done=%0d",done_cnt); fails=fails+1; end
   else if(ec!==0) begin $display("FAIL queue ec=%0d",ec); fails=fails+1; end
   else $display("PASS queue counters");
   if(getw(32'h00100200)!==32'hff0a0b0c) begin
    $display("FAIL queue desc0 pixel=%h",getw(32'h00100200)); fails=fails+1;
   end else $display("PASS queue desc0 solid");
   if(getw(32'h00100300)!==32'hff40c0ff) begin
    $display("FAIL queue desc1 pixel=%h",getw(32'h00100300)); fails=fails+1;
   end else $display("PASS queue desc1 copy");
   if(getw(32'h00100400)!==32'hff40c0ff) begin
    $display("FAIL queue desc2 pixel=%h (want ffc0c0ff src-over-black)",getw(32'h00100400));
    fails=fails+1;
   end else $display("PASS queue desc2 affine");
  end

  // Exact clipping across both a 4 KiB destination boundary and 32-pixel chunks.
  begin : clip_test
   reg [31:0] skips0,skips1;
   apb_read(16'h88,skips0);
   for(int j=0;j<160;j++) poke(32'h00150ff0+j*4,32'hff090909);
   for(int j=0;j<64;j++) poke(32'h00160000+j*4,32'hff100000|j);
   do_cmd_f(7,32'h00160000,32'h00150ff0,80,2,32,320,0,255,0,
            32'h10000,0,0,32'h10000,-32'sh200000,0,8,8,3,0);
   for(int y=0;y<2;y++) for(int x=0;x<80;x++) begin
    if(getw(32'h00150ff0+(y*80+x)*4)!==
       ((x>=32 && x<40) ? (32'hff100000|(y*8+x-32)) : 32'hff090909))
     $fatal(1,"clipped pixel mismatch x=%0d y=%0d",x,y);
   end
   apb_read(16'h88,skips1);
   if(skips1<=skips0) $fatal(1,"empty chunks did not skip traffic");
   $display("PASS exact clipping: skipped %0d pixels",skips1-skips0);
  end

  // One immutable texture reused eight times, then CPU changes it between
  // doorbells. The first batch must hit; the second must fetch the new pixels.
  begin : cache_test
   reg [31:0] done0,hits0,hits1,st;
   for(int n=0;n<8;n++) begin
    for(int j=0;j<20;j++) desc_word(32'h00380000,n,j,0);
    desc_word(32'h00380000,n,0,7);
    desc_word(32'h00380000,n,1,32'h00160000);
    desc_word(32'h00380000,n,2,32'h00170000+n*256);
    desc_word(32'h00380000,n,3,8); desc_word(32'h00380000,n,4,8);
    desc_word(32'h00380000,n,5,32); desc_word(32'h00380000,n,6,32);
    desc_word(32'h00380000,n,9,255);
    desc_word(32'h00380000,n,10,32'h10000); desc_word(32'h00380000,n,13,32'h10000);
    desc_word(32'h00380000,n,16,8); desc_word(32'h00380000,n,17,8);
    desc_word(32'h00380000,n,18,3); desc_word(32'h00380000,n,19,8);
   end
   for(int pass=0;pass<2;pass++) begin
    if(pass==1) poke(32'h00160000,32'hffabcdef);
    apb_read(16'h80,hits0); apb_read(16'h74,done0);
    apb_write(16'h6c,32'h00380000); apb_write(16'h70,8); apb_write(16'h08,4);
    for(int g=0;g<100000;g++) begin
     apb_read(16'h04,st);
     if(!st[0]) break;
     if(g==99999) $fatal(1,"cached queue timeout");
    end
    apb_read(16'h80,hits1);
    if(hits1-hits0!=7) $fatal(1,"expected 7 cache hits, got %0d",hits1-hits0);
    for(int n=0;n<8;n++) for(int j=0;j<64;j++)
     if(getw(32'h00170000+n*256+j*4)!==getw(32'h00160000+j*4))
      $fatal(1,"cache stale/wrong pixel pass=%0d n=%0d j=%0d",pass,n,j);
   end
   $display("PASS texture reuse and CPU upload invalidation between batches");
  end

  // Wider rect ping-pong and affine chunks, with both source/dst 4 KiB splits.
  apb_write(16'h9c,128);
  for(int j=0;j<520;j++) poke(32'h00190ff0+j*4,32'hff010000|j);
  do_cmd_f(2,32'h00190ff0,32'h001a0ffc,260,2,1040,1040,0,255,0,
           0,0,0,0,0,0,0,0,3,0);
  for(int j=0;j<520;j++)
   if(getw(32'h001a0ffc+j*4)!==getw(32'h00190ff0+j*4)) $fatal(1,"long rect mismatch %0d",j);
  do_cmd_f(7,32'h00140000,32'h001b0ff0,260,2,256,1040,0,255,0,
           32'h10000,0,0,32'h10000,0,0,64,32,3,1);
  for(int y=0;y<2;y++) for(int x=0;x<260;x++)
   if(getw(32'h001b0ff0+(y*260+x)*4)!==(32'hff000000|(y<<8)|(x%64)))
    $fatal(1,"long affine mismatch x=%0d y=%0d",x,y);
  $display("PASS 128-beat rect/affine with 4 KiB boundaries");
  if(overlap_cycles==0) $fatal(1,"affine read/write never overlapped");
  $display("PASS affine read/write overlapped for %0d cycles",overlap_cycles);

  if(fails==0) begin
   // One write burst = one AW handshake = one B response. A master that keeps
   // AWVALID asserted past its handshake (e.g. while streaming its W beats) makes
   // the port accept a phantom burst, so the counts must be equal.
   if(aw_hs!==b_hs) begin
    $display("FAIL aw/b handshake count: aw=%0d b=%0d",aw_hs,b_hs); fails=fails+1;
   end else $display("PASS aw/b handshake count aw=%0d b=%0d",aw_hs,b_hs);
  end
  if(fails==0) $display("ALL PASS");
  else $display("%0d FAILURES",fails);
  $finish;
 end
endmodule
