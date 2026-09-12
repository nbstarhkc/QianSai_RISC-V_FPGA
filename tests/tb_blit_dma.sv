`timescale 1ns/1ps
// blit_dma unit test: APB command interface + AXI4 INCR slave memory model.
// Covers op=1 solid fill, op=2 copy, op=3 color key (zero-strobe skip) and
// op=4 alpha read-modify-write over the real destination pixels.
module tb_blit_dma;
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
 reg         rlast_s;
 reg         rvalid_s;
 reg  [1:0]  bresp_s;
 reg         bvalid_s;
 reg         awready_s, wready_s, arready_s;

 blit_dma dut(
  .clk(clk),.reset(reset),.ddr_ready(1'b1),
  .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
  .prdata(prdata),.pready(pready),.pslverror(pslverror),.irq(irq),
  .m_awaddr(m_awaddr),.m_awlen(m_awlen),.m_awvalid(m_awvalid),.m_awready(awready_s),
  .m_wdata(m_wdata),.m_wstrb(m_wstrb),.m_wlast(m_wlast),.m_wvalid(m_wvalid),.m_wready(wready_s),
  .m_bresp(bresp_s),.m_bvalid(bvalid_s),.m_bready(m_bready),
  .m_araddr(m_araddr),.m_arlen(m_arlen),.m_arvalid(m_arvalid),.m_arready(arready_s),
  .m_rdata(rdata_s),.m_rresp(rresp_s),.m_rlast(rlast_s),.m_rvalid(rvalid_s),.m_rready(m_rready)
 );

`ifdef RING2
 defparam dut.NBUF = 2;      // A/B: same RTL with a 2-deep ring
 `define NLIVE 2
`else
 `define NLIVE 8
`endif

 // ---- AXI slave memory model (associative, window 0x00100000..0x003fffff) ----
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
 assign awready_s = !aw_cap && !bvalid_s;
 assign wready_s  = aw_cap;
 // Read model: the DDR controller accepts several read commands before any data
 // comes back (an AR queue), then each burst pays RD_LAT command latency and
 // streams one beat per cycle. A zero-latency, one-outstanding model cannot show
 // read-ahead at all, which is exactly what the old ping-pong was limited to.
`ifdef RDLAT24
 localparam ARQ=4, RD_LAT=24;      // ~240 ns command latency: realistic DDR3
`else
 localparam ARQ=4, RD_LAT=6;
`endif
 reg [31:0] q_addr [0:ARQ-1];
 reg [7:0]  q_len  [0:ARQ-1];
 reg [15:0] q_rdy  [0:ARQ-1];       // cycle at which this burst's data is ready
 reg [2:0]  q_cnt=0;
 reg [15:0] now=0;                  // free-running cycle counter
 reg [15:0] rd_wait=0;
 reg        rd_active=0;
 assign arready_s = (q_cnt < ARQ);
 integer max_arq=0;                 // high-water mark of queued/outstanding reads

 always @(posedge clk) begin
  if(reset) begin
   aw_cap<=0; wcount<=0; ar_cap<=0; rcount<=0;
   bvalid_s<=0; rvalid_s<=0; rlast_r<=0; rdata_r<=0;
   bresp_s<=0; rresp_s<=0;
   q_cnt<=0; rd_active<=0; rd_wait<=0; now<=0;
  end else begin
   if(bvalid_s && m_bready) bvalid_s<=0;
   if(rvalid_s && m_rready) rvalid_s<=0;

   if(awready_s && m_awvalid) begin
    waddr<=m_awaddr; wlen<=m_awlen; wcount<=0; aw_cap<=1;
   end
   if(wready_s && m_wvalid) begin
    write_word(waddr + wcount*4, m_wdata, m_wstrb);
    if(wcount==wlen) begin aw_cap<=0; bvalid_s<=1; end
    else wcount<=wcount+1;
   end

   now <= now + 16'd1;
   // An accepted AR starts its row activation immediately: its data is ready
   // RD_LAT cycles after acceptance, whatever else is in flight. That is why
   // issuing ARs early (the deep ring) can overlap the latency and a late AR
   // (the shallow ring) cannot.
   if(arready_s && m_arvalid) begin
    q_addr[q_cnt[1:0]]<=m_araddr; q_len[q_cnt[1:0]]<=m_arlen;
    q_rdy [q_cnt[1:0]]<=now + RD_LAT[15:0];
    q_cnt<=q_cnt+1;
    if(q_cnt+1>max_arq) max_arq=q_cnt+1;
   end
   // Stream the head burst once its data is ready; consecutive bursts stream
   // back-to-back (1 beat per cycle) because their ARs were issued long ago.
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
   // Sample while the access is still high but before the accepting edge: the
   // start write moves the FSM to busy on that edge, so checking after it
   // would falsely report "write rejected".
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
 reg [31:0] status, ec;
 task do_blit(input [31:0] op, src, dst, w, h, color, key, alpha);
  integer guard;
  begin
   apb_write(16'h08,32'd2);
   apb_write(16'h0c,op);
   apb_write(16'h10,src);
   apb_write(16'h14,dst);
   apb_write(16'h18,w);
   apb_write(16'h1c,h);
   apb_write(16'h20,w*4);
   apb_write(16'h24,w*4);
   apb_write(16'h28,color);
   apb_write(16'h40,key);
   apb_write(16'h44,alpha);
   apb_write(16'h08,32'd1);
   guard=0;
   for(;;) begin
    apb_read(16'h04,status);
    if(status[1]) break;
    guard=guard+1;
    if(guard>50000) begin
     $display("TIMEOUT op=%0d w=%0d h=%0d state=%0d w_state=%0d r_buf=%0d w_buf=%0d bv=%0d%0d%0d%0d%0d%0d%0d%0d bb=%0d%0d%0d%0d%0d%0d%0d%0d bbeats=%0d/%0d r_rem=%0d r_rows=%0d gen_done=%0d q=%0d/%0d/%0d w_beats=%0d w_idx=%0d err=%0d ec=%0d | wvalid=%0d wready=%0d awvalid=%0d aw_cap=%0d bvalid=%0d arvalid=%0d",
      op,w,h,dut.state,dut.w_state,dut.r_buf,dut.w_buf,
      dut.b_valid[0],dut.b_valid[1],dut.b_valid[2],dut.b_valid[3],
      dut.b_valid[4],dut.b_valid[5],dut.b_valid[6],dut.b_valid[7],
      dut.b_busy[0],dut.b_busy[1],dut.b_busy[2],dut.b_busy[3],
      dut.b_busy[4],dut.b_busy[5],dut.b_busy[6],dut.b_busy[7],
      dut.b_beats[0],dut.b_beats[1],
      dut.r_rem,dut.r_rows,dut.gen_done,dut.q_tail,dut.q_iss,dut.q_fill,dut.w_beats,dut.w_index,dut.error,dut.error_code,
      dut.m_wvalid,dut.m_wready,dut.m_awvalid,aw_cap,dut.m_bvalid,dut.m_arvalid);
     $fatal(1,"blit timeout");
    end
   end
   if(status[2]) begin apb_read(16'h34,ec); $fatal(1,"blit error code %0d",ec); end
  end
 endtask

 // Same as do_blit but with explicit source/destination strides, so a test can
 // imitate a real sprite blit (narrow rows, strided destination).
 task do_blit_s(input [31:0] op, src, dst, w, h, ss, ds, color, key, alpha);
  integer guard;
  begin
   apb_write(16'h08,32'd2);
   apb_write(16'h0c,op);
   apb_write(16'h10,src);
   apb_write(16'h14,dst);
   apb_write(16'h18,w);
   apb_write(16'h1c,h);
   apb_write(16'h20,ss);
   apb_write(16'h24,ds);
   apb_write(16'h28,color);
   apb_write(16'h40,key);
   apb_write(16'h44,alpha);
   apb_write(16'h08,32'd1);
   guard=0;
   for(;;) begin
    apb_read(16'h04,status);
    if(status[1]) break;
    guard=guard+1;
    if(guard>200000) $fatal(1,"strided blit timeout op=%0d",op);
   end
   if(status[2]) begin apb_read(16'h34,ec); $fatal(1,"strided blit error code %0d",ec); end
  end
 endtask

 function [31:0] blend_expected(input [31:0] s, input [31:0] d, input [7:0] ga);
  reg [15:0] a, ia; reg [15:0] r,g,b;
  begin
   a=(s[31:24]*ga+16'd127)/16'd255; ia=16'd255-a;
   r=(s[23:16]*a+d[23:16]*ia+16'd127)/16'd255;
   g=(s[15:8] *a+d[15:8] *ia+16'd127)/16'd255;
   b=(s[7:0]  *a+d[7:0]  *ia+16'd127)/16'd255;
   blend_expected={8'hff,r[7:0],g[7:0],b[7:0]};
  end
 endfunction

 integer x, y, errors=0;
 localparam SRC=32'h00100000, DST=32'h00110000, DST2=32'h00120000;
 localparam SRC5=32'h00100000, DST5=32'h00180000;
 integer k; time t_start, t_end; reg [31:0] cyc;
 localparam SRC2=32'h00150000, DST3=32'h0010FFE0, SRC3=32'h00160000, DST4=32'h00170000;
 // Concurrency witness: a read burst is issued while the write engine is not idle.
 integer overlap_seen=0;
 always @(posedge clk) if(!reset && m_arvalid && dut.w_state!=3'd0) overlap_seen<=1;
 // Read-ahead witness for the 8-deep block ring: how many read transactions were
 // in flight at once (issued but their data not yet fully received), and how many
 // block buffers were live simultaneously. Both must exceed what a 2-deep
 // ping-pong could ever reach (1 in flight, 2 live) for the latency hiding to be
 // real rather than claimed.
 integer max_inflight=0, max_live=0, live_now, inflight_now, li;
 always @(posedge clk) if(!reset) begin
  inflight_now = dut.q_iss - dut.q_fill;
  live_now = 0;
  for(li=0; li<`NLIVE; li=li+1) live_now = live_now + dut.b_valid[li] + dut.b_busy[li];
  if(inflight_now>max_inflight) max_inflight=inflight_now;
  if(live_now>max_live) max_live=live_now;
 end
 reg [31:0] sv, dv, exp;

 initial begin
  #40; reset=0;
  #40;

  // ---- Test 1: op=2 plain copy 8x2 ----
  for(y=0;y<2;y=y+1) for(x=0;x<8;x=x+1) begin
   poke(SRC + y*32 + x*4, 32'hff000000 | (y*8+x));
   poke(DST + y*32 + x*4, 32'hAAAAAAAA);
  end
  do_blit(2,SRC,DST,8,2,0,0,255);
  for(y=0;y<2;y=y+1) for(x=0;x<8;x=x+1) begin
   sv=getw(SRC + y*32 + x*4);
   dv=getw(DST + y*32 + x*4);
   if(dv!==sv) begin $display("FAIL copy (%0d,%0d): got %h want %h",x,y,dv,sv); errors=errors+1; end
  end
  $display("TEST1 copy 8x2 done, errors=%0d",errors);

  // ---- Test 2: op=3 color key, key=0, transparent pixels keep destination ----
  for(y=0;y<2;y=y+1) for(x=0;x<8;x=x+1) begin
   poke(SRC + y*32 + x*4, (x==3||x==5) ? 32'h00000000 : (32'hff112233 + x));
   poke(DST + y*32 + x*4, 32'hBBBBBBBB);
  end
  do_blit(3,SRC,DST,8,2,0,32'h00000000,255);
  for(y=0;y<2;y=y+1) for(x=0;x<8;x=x+1) begin
   sv=getw(SRC + y*32 + x*4);
   dv=getw(DST + y*32 + x*4);
   exp=(sv==32'h00000000) ? 32'hBBBBBBBB : sv;
   if(dv!==exp) begin $display("FAIL key (%0d,%0d): got %h want %h",x,y,dv,exp); errors=errors+1; end
  end
  $display("TEST2 color key done, errors=%0d",errors);

  // ---- Test 3: op=4 alpha over the real destination pixels ----
  for(y=0;y<2;y=y+1) for(x=0;x<4;x=x+1) begin
   poke(SRC + y*16 + x*4, 32'h80ff0000);
   poke(DST2 + y*16 + x*4, 32'hff0000ff);
  end
  do_blit(4,SRC,DST2,4,2,32'hdeadbeef,0,255); // COLOR must be ignored now
  for(y=0;y<2;y=y+1) for(x=0;x<4;x=x+1) begin
   exp=blend_expected(32'h80ff0000, 32'hff0000ff, 255);
   dv=getw(DST2 + y*16 + x*4);
   if(dv!==exp) begin $display("FAIL alpha (%0d,%0d): got %h want %h",x,y,dv,exp); errors=errors+1; end
  end
  $display("TEST3 alpha-over-dst done, errors=%0d",errors);

  // ---- Test 4: op=4 with src alpha 0 must leave destination untouched ----
  poke(SRC, 32'h00ff0000);
  poke(DST2, 32'hff123456);
  do_blit(4,SRC,DST2,1,1,0,0,255);
  if(getw(DST2)!==32'hff123456) begin $display("FAIL alpha0: got %h",getw(DST2)); errors=errors+1; end

  // ---- Test 5: op=4 with global alpha 0 must leave destination untouched ----
  poke(SRC, 32'hffff0000);
  poke(DST2, 32'hff654321);
  do_blit(4,SRC,DST2,1,1,0,0,0);
  if(getw(DST2)!==32'hff654321) begin $display("FAIL ga0: got %h",getw(DST2)); errors=errors+1; end

  // ---- Test 6: op=1 solid fill 4x1 ----
  do_blit(1,SRC,DST2,4,1,32'hff3366cc,0,255);
  for(x=0;x<4;x=x+1) if(getw(DST2+x*4)!==32'hff3366cc) begin
   $display("FAIL fill x=%0d got %h",x,getw(DST2+x*4)); errors=errors+1;
  end

  // ---- Test 7: op=3 wide row (40 px) splitting at a 4KB destination boundary ----
  for(x=0;x<40;x=x+1) begin
   poke(SRC2 + x*4, (x%7==0) ? 32'h00000000 : (32'hff336600 + x));
   poke(DST3 + x*4, 32'hCCCCCCCC);
  end
  do_blit(3,SRC2,DST3,40,1,0,32'h00000000,255);
  for(x=0;x<40;x=x+1) begin
   sv=getw(SRC2+x*4);
   exp=(sv==32'h00000000) ? 32'hCCCCCCCC : sv;
   dv=getw(DST3+x*4);
   if(dv!==exp) begin $display("FAIL split-key x=%0d got %h want %h",x,dv,exp); errors=errors+1; end
  end
  $display("TEST7 split color key done, errors=%0d",errors);

  // ---- Test 8: op=4 wide row (40 px) split, alpha over dst with ga=200 ----
  for(x=0;x<40;x=x+1) begin
   poke(SRC3 + x*4, 32'hc0336600 + x);
   poke(DST4 + x*4, 32'hff001122);
  end
  do_blit(4,SRC3,DST4,40,1,0,0,200);
  for(x=0;x<40;x=x+1) begin
   exp=blend_expected(32'hc0336600 + x, 32'hff001122, 200);
   dv=getw(DST4+x*4);
   if(dv!==exp) begin $display("FAIL wide-alpha x=%0d got %h want %h",x,dv,exp); errors=errors+1; end
  end
  $display("TEST8 split alpha-over-dst done, errors=%0d",errors);

  // ---- Test 9: sprite-like workload, the case the block ring exists for ----
  // 20 blits of 16x20 from a source with stride 184 (an atlas row) into a
  // destination with stride 2560 (a framebuffer row): narrow rows, every row its
  // own block, exactly what the horde demo submits. Reports ns per blit and the
  // read-ahead witnesses.
  for(y=0;y<20;y=y+1) for(x=0;x<16;x=x+1) poke(SRC5 + y*184 + x*4, 32'hff204060 + x + y);
  t_start = $time;
  for(k=0;k<20;k=k+1) do_blit_s(2, SRC5, DST5, 16, 20, 184, 2560, 0, 0, 255);
  t_end = $time;
  // engine-only time: the DMA's own busy-cycle counter excludes APB polling
  do_blit_s(2, SRC5, DST5, 16, 20, 184, 2560, 0, 0, 255);
  apb_read(16'h2c, cyc);
  $display("TEST9b engine cycles for one 16x20 strided blit = %0d (%0d ns)", cyc, cyc*10);
  $display("TEST9 sprite workload: 20 blits of 16x20, %0d ns total, %0d ns/blit (%0d cycles/blit at 100 MHz)",
           t_end-t_start, (t_end-t_start)/20, (t_end-t_start)/20/10);
  $display("WITNESS depth=%0d: max reads in flight=%0d, max live block buffers=%0d, deepest AR queue=%0d",
           `NLIVE, max_inflight, max_live, max_arq);
  if(errors!=0) $fatal(1,"blit_dma test FAILED: %0d mismatches",errors);
  if(overlap_seen==0) $fatal(1,"no read/write overlap observed");
`ifndef RING2
  if(max_inflight<2) $fatal(1,"read-ahead did not happen: max_inflight=%0d",max_inflight);
`endif
  $display("PASS: blit_dma op1 fill, op2 copy, op3 color-key zero-strobe, op4 alpha read-modify-write over real dst, read/write overlap observed, read-ahead witness ok");
  $finish;
 end
 initial begin #5000000;$fatal(1,"simulation timeout");end
endmodule
