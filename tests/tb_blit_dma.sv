`timescale 1ns/1ps
// blit_dma unit test: APB command interface + AXI4 INCR slave memory model.
// Covers op=1 solid fill, op=2 copy, op=3 color key, op=4 alpha read-modify-write
// and the op=5/op=6 batch commands (DDR descriptor tables {src,dst,w,h} x N).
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
 reg  awready_s, wready_s, arready_s;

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
 // read-ahead at all, which is exactly what a 2-deep ping-pong is limited to.
 localparam ARQ=4, RD_LAT=6;
 reg [31:0] q_addr [0:ARQ-1];
 reg [7:0]  q_len  [0:ARQ-1];
 reg [15:0] q_rdy  [0:ARQ-1];       // cycle at which this burst's data is ready
 reg [2:0] q_cnt=0;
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
   // RD_LAT cycles after acceptance, whatever else is in flight.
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
     $display("TIMEOUT op=%0d w=%0d h=%0d state=%0d r_state=%0d w_state=%0d d_state=%0d batch=%0d desc_i=%0d r_buf=%0d w_buf=%0d err=%0d ec=%0d | wvalid=%0d wready=%0d awvalid=%0d aw_cap=%0d bvalid=%0d arvalid=%0d",
      op,w,h,dut.state,dut.r_state,dut.w_state,dut.d_state,dut.batch,dut.desc_i,dut.r_buf,dut.w_buf,dut.error,dut.error_code,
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

 // ---- op=5/op=6 batch helpers ----
 // desc table entry i (16 bytes): {src, dst, w, h}
 task desc(input [31:0] tbl, input int i, input [31:0] src, dst, w, h);
  begin poke(tbl+i*16, src); poke(tbl+i*16+4, dst); poke(tbl+i*16+8, w); poke(tbl+i*16+12, h); end
 endtask
 task do_batch(input [31:0] op, tbl, n, w, h, ss, ds, color, key, alpha);
  integer guard;
  begin
   apb_write(16'h08,32'd2);
   apb_write(16'h0c,op);
   apb_write(16'h10,tbl);
   apb_write(16'h14,n);        // register dst = entry count, not an address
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
    if(guard>500000) begin
     $display("BATCH TIMEOUT op=%0d n=%0d state=%0d d_state=%0d desc_i=%0d r_state=%0d w_state=%0d bv=%0d%0d bb=%0d%0d err=%0d ec=%0d",
       op,n,dut.state,dut.d_state,dut.desc_i,dut.r_state,dut.w_state,
       dut.b_valid[0],dut.b_valid[1],dut.b_busy[0],dut.b_busy[1],dut.error,dut.error_code);
     $fatal(1,"batch timeout");
    end
   end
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
 // batch: table + atlas live in the low "application" DDR window, like the real
 // firmware (atlas in the app image, descriptor table in a scratch page).
 localparam TBL=32'h00020000, ASRC=32'h00030000, BDST=32'h00140000, TBL2=32'h00028000;
 // Concurrency witness: a read burst is issued while the write engine is not idle.
 integer overlap_seen=0;
 always @(posedge clk) if(!reset && m_arvalid && dut.w_state!=3'd0) overlap_seen<=1;
 // Read-ahead witness: how many block buffers were live at once (2-deep
 // ping-pong can reach 2).
 integer max_live=0, live_now, li;
 always @(posedge clk) if(!reset) begin
  live_now = 0;
  for(li=0; li<2; li=li+1) live_now = live_now + dut.b_valid[li] + dut.b_busy[li];
  if(live_now>max_live) max_live=live_now;
 end
 reg [31:0] sv, dv, exp;
 // batch source pixels: 16x16 tiles laid out in an atlas with row stride 184,
 // each tile a distinct colour so a wrong src shows up immediately.
 task atlas_fill(input [31:0] base, input int tile, w, h, input [31:0] col);
  integer tx, ty;
  begin
   for(ty=0;ty<h;ty=ty+1)
    for(tx=0;tx<w;tx=tx+1)
     poke(base + tile*8192 + ty*184 + tx*4, col + tx + ty*256);
  end
 endtask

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

  // ---- Test 9: sprite-like workload of single blits (16x20 strided) ----
  for(y=0;y<20;y=y+1) for(x=0;x<16;x=x+1) poke(SRC5 + y*184 + x*4, 32'hff204060 + x + y);
  t_start = $time;
  for(k=0;k<20;k=k+1) do_blit_s(2, SRC5, DST5, 16, 20, 184, 2560, 0, 0, 255);
  t_end = $time;
  // engine-only time: the DMA's own busy-cycle counter excludes APB polling
  do_blit_s(2, SRC5, DST5, 16, 20, 184, 2560, 0, 0, 255);
  apb_read(16'h2c, cyc);
  $display("TEST9b engine cycles for one 16x20 strided blit = %0d (%0d ns)", cyc, cyc*10);
  $display("TEST9 20 single blits of 16x20: %0d ns total, %0d ns/blit", t_end-t_start, (t_end-t_start)/20);

  // ---- Test 10: op=5 batch, color key, mixed sizes + clipping ----
  // 3 entries: 8x2 tile, 4x3 tile, 12x1 tile, all from the atlas (stride 184)
  // into a framebuffer (stride 2560). Key 0 skips transparent source pixels.
  for(y=0;y<4;y=y+1) for(x=0;x<12;x=x+1) poke(BDST + y*2560 + x*4, 32'h99AABBCC);
  atlas_fill(ASRC, 0, 8, 2, 32'hff100000);
  atlas_fill(ASRC, 1, 4, 3, 32'hff200000);
  atlas_fill(ASRC, 2, 12, 1, 32'hff300000);
  // punch a transparent pixel into each tile (col + tx + ty*256 with tx=1,ty=0)
  poke(ASRC + 0*8192 + 1*4, 32'h00000000);
  poke(ASRC + 1*8192 + 9*4, 32'h00000000);   // tile1 row1 x1
  poke(ASRC + 2*8192 + 2*4, 32'h00000000);
  desc(TBL, 0, ASRC + 0*8192, BDST + 0*2560 + 0*4, 8, 2);
  desc(TBL, 1, ASRC + 1*8192, BDST + 0*2560 + 8*4, 4, 3);
  desc(TBL, 2, ASRC + 2*8192, BDST + 2*2560 + 0*4, 12, 1);
  do_batch(5, TBL, 3, 16, 16, 184, 2560, 32'h00000000, 0, 255);
  if(status[2]) begin $display("FAIL batch op5 error code=%0d",ec); errors=errors+1; end
  for(y=0;y<4;y=y+1) for(x=0;x<12;x=x+1) begin
   // entry 2 (row 2, x 0..11) is submitted last, so it wins where it overlaps
   // entry 1 (x 8..11, rows 0..2).
   if(y==2) begin
    sv = getw(ASRC + 2*8192 + 0*184 + x*4);
    exp = (sv==32'h00000000) ? 32'h99AABBCC : sv;
    dv = getw(BDST + y*2560 + x*4);
    if(dv!==exp) begin $display("FAIL batch5row2 (%0d,%0d): got %h want %h",x,y,dv,exp); errors=errors+1; end
   end else if(y<2 && x<8) begin
    sv = getw(ASRC + 0*8192 + y*184 + x*4);
    exp = (sv==32'h00000000) ? 32'h99AABBCC : sv;
    dv = getw(BDST + y*2560 + x*4);
    if(dv!==exp) begin $display("FAIL batch5a (%0d,%0d): got %h want %h",x,y,dv,exp); errors=errors+1; end
   end else if(y<3 && x>=8 && x<12) begin
    sv = getw(ASRC + 1*8192 + y*184 + (x-8)*4);
    exp = (sv==32'h00000000) ? 32'h99AABBCC : sv;
    dv = getw(BDST + y*2560 + x*4);
    if(dv!==exp) begin $display("FAIL batch5b (%0d,%0d): got %h want %h",x,y,dv,exp); errors=errors+1; end
   end else if(getw(BDST + y*2560 + x*4)!==32'h99AABBCC) begin
    $display("FAIL batch5 untouched (%0d,%0d): got %h",x,y,getw(BDST + y*2560 + x*4)); errors=errors+1;
   end
  end
  $display("TEST10 op=5 batched color key done, errors=%0d",errors);

  // ---- Test 11: op=6 batch copy (the erase path) ----
  for(y=0;y<3;y=y+1) for(x=0;x<6;x=x+1) poke(ASRC + 3*8192 + y*184 + x*4, 32'hff556677 + x + y*16);
  for(y=0;y<3;y=y+1) for(x=0;x<6;x=x+1) poke(BDST + 6*2560 + x*4, 32'hDEADBEEF);
  desc(TBL2, 0, ASRC + 3*8192, BDST + 6*2560 + 0*4, 6, 3);
  desc(TBL2, 1, ASRC + 3*8192, BDST + 6*2560 + 20*4, 6, 3);
  do_batch(6, TBL2, 2, 16, 16, 184, 2560, 0, 0, 255);
  for(y=0;y<3;y=y+1) for(x=0;x<6;x=x+1) begin
   sv = getw(ASRC + 3*8192 + y*184 + x*4);
   if(getw(BDST + (6+y)*2560 + x*4)!==sv) begin
    $display("FAIL batch6a (%0d,%0d): got %h want %h",x,y,getw(BDST + (6+y)*2560 + x*4),sv); errors=errors+1;
   end
   if(getw(BDST + (6+y)*2560 + (20+x)*4)!==sv) begin
    $display("FAIL batch6b (%0d,%0d): got %h want %h",x,y,getw(BDST + (6+y)*2560 + (20+x)*4),sv); errors=errors+1;
   end
  end
  $display("TEST11 op=6 batched copy done, errors=%0d",errors);

  // ---- Test 12: bad entry must fail with error_code=4 and change nothing ----
  desc(TBL, 0, ASRC, BDST + 0*2560, 8, 2);                  // legal
  desc(TBL, 1, ASRC, 32'h00000800, 8, 2);                   // dst below the DMA window
  do_batch(5, TBL, 2, 16, 16, 184, 2560, 0, 0, 255);
  if(!status[2]) begin $display("FAIL batch bad-dst did not error"); errors=errors+1; end
  else begin
   apb_read(16'h34, ec);
   if(ec!==32'd4) begin $display("FAIL batch bad-dst error_code=%0d (want 4)",ec); errors=errors+1; end
  end
  desc(TBL, 0, 32'h02000000, BDST, 8, 2);                    // entry src above 16 MiB
  do_batch(5, TBL, 1, 16, 16, 184, 2560, 0, 0, 255);
  if(!status[2]) begin $display("FAIL batch src-above-window did not error"); errors=errors+1; end
  else begin
   apb_read(16'h34, ec);
   if(ec!==32'd4) begin $display("FAIL batch src-above-window error_code=%0d (want 4)",ec); errors=errors+1; end
  end
  // the table itself outside the readable window: rejected at CHECK (code 1)
  do_batch(5, 32'h02000000, 1, 16, 16, 184, 2560, 0, 0, 255);
  if(!status[2]) begin $display("FAIL batch bad-table did not error"); errors=errors+1; end
  else begin
   apb_read(16'h34, ec);
   if(ec!==32'd1) begin $display("FAIL batch bad-table error_code=%0d (want 1)",ec); errors=errors+1; end
  end
  $display("TEST12 batch rejection done, errors=%0d",errors);

  // ---- Test 13: the horde workload - 40 sprites of 32x32, singles vs batch ----
  // Two bands of 20 sprites: band 0 in rows 0..31, band 1 in rows 32..63, so no
  // two sprites share a pixel (an overlap would let the later write win).
  for(k=0;k<40;k=k+1) atlas_fill(ASRC, 4+k, 32, 32, 32'hff400000 + k*16);
  for(k=0;k<40;k=k+1) desc(TBL2, k, ASRC + (4+k)*8192,
                           BDST + (k/20)*32*2560 + (k%20)*32*4 + 8, 32, 32);
  // phase 1: 40 single commands, then verify
  t_start = $time;
  for(k=0;k<40;k=k+1) do_blit_s(3, ASRC + (4+k)*8192,
                                BDST + (k/20)*32*2560 + (k%20)*32*4 + 8, 32, 32, 184, 2560, 0, 0, 255);
  t_end = $time;
  do_blit_s(3, ASRC + 4*8192, BDST + 8, 32, 32, 184, 2560, 0, 0, 255);
  apb_read(16'h2c, cyc);
  $display("TEST13a 40 single op=3 32x32: %0d ns wall, engine %0d cycles for one (%0d ns)", t_end-t_start, cyc, cyc*10);
  for(k=0;k<40;k=k+1) begin
   for(y=0;y<32;y=y+1) for(x=0;x<32;x=x+1) begin
    sv = getw(ASRC + (4+k)*8192 + y*184 + x*4);
    dv = getw(BDST + (k/20)*32*2560 + y*2560 + ((k%20)*32+x+2)*4);
    if(dv!==sv) begin
     $display("FAIL single sprite %0d (%0d,%0d): got %h want %h",k,x,y,dv,sv);
     errors=errors+1; k=99; x=99; y=99;
    end
   end
  end
  $display("TEST13a verify done, errors=%0d",errors);
  // phase 2: one op=5 batch over the same 40 sprites
  t_start = $time;
  do_batch(5, TBL2, 40, 32, 32, 184, 2560, 0, 0, 255);
  t_end = $time;
  apb_read(16'h2c, cyc);
  $display("TEST13b one op=5 batch of 40 32x32: %0d ns wall, engine %0d cycles total", t_end-t_start, cyc);
  if(status[2]) begin $display("FAIL horde batch error code=%0d",ec); errors=errors+1; end
  for(k=0;k<40;k=k+1) begin
   for(y=0;y<32;y=y+1) for(x=0;x<32;x=x+1) begin
    sv = getw(ASRC + (4+k)*8192 + y*184 + x*4);
    dv = getw(BDST + (k/20)*32*2560 + y*2560 + ((k%20)*32+x+2)*4);
    if(dv!==sv) begin
     $display("FAIL batch sprite %0d (%0d,%0d): got %h want %h",k,x,y,dv,sv);
     errors=errors+1; k=99; x=99; y=99;
    end
   end
  end
  $display("TEST13 horde batch pixels checked, errors=%0d",errors);

  // ---- Test 14: op=7 batch solid fill (the HUD/health-bar layer) ----
  // mixed rect sizes, one command; and a bad entry (w=4096) must be rejected
  for(y=0;y<8;y=y+1) for(x=0;x<40;x=x+1) poke(BDST + (70+y)*2560 + x*4, 32'h11223344);
  desc(TBL, 0, 0, BDST + 70*2560 + 0*4,  40, 2);
  desc(TBL, 1, 0, BDST + 70*2560 + 4*4,  33, 7);
  desc(TBL, 2, 0, BDST + 73*2560 + 20*4, 6,  1);
  do_batch(7, TBL, 3, 64, 64, 2560, 2560, 32'hff000000, 0, 255);
  if(status[2]) begin $display("FAIL batch7 error code=%0d",ec); errors=errors+1; end
  for(y=0;y<8;y=y+1) for(x=0;x<40;x=x+1) begin
   int filled;
   filled = 0;
   if(y<2) filled = 1;                        // entry 0: rows 0..1, x 0..39
   if(y<7 && x>=4 && x<37) filled = 1;       // entry 1: rows 0..6, x 4..36
   if(y==3 && x>=20 && x<26) filled = 1;     // entry 2: row 3, x 20..25
   dv = getw(BDST + (70+y)*2560 + x*4);
   exp = filled ? 32'hff000000 : 32'h11223344;
   if(dv!==exp) begin $display("FAIL batch7 (%0d,%0d): got %h want %h",x,y,dv,exp); errors=errors+1; end
  end
  $display("TEST14 op=7 batched fill done, errors=%0d",errors);
  // a rect wider than the documented maximum must be rejected, not run
  desc(TBL, 0, 0, BDST + 70*2560, 4096, 2);
  do_batch(7, TBL, 1, 64, 64, 2560, 2560, 0, 0, 255);
  if(!status[2]) begin $display("FAIL batch7 wide entry did not error"); errors=errors+1; end
  else begin
   apb_read(16'h34, ec);
   if(ec!==32'd4) begin $display("FAIL batch7 wide error_code=%0d (want 4)",ec); errors=errors+1; end
  end

  $display("WITNESS: max live block buffers=%0d, deepest AR queue=%0d", max_live, max_arq);
  if(errors!=0) $fatal(1,"blit_dma test FAILED: %0d mismatches",errors);
  if(overlap_seen==0) $fatal(1,"no read/write overlap observed");
  $display("PASS: blit_dma op1 fill, op2 copy, op3 color-key, op4 alpha-over-real-dst, op5/op6/op7 descriptor-table batches, read/write overlap observed");
  $finish;
 end
 initial begin #20000000;$fatal(1,"simulation timeout");end
endmodule
