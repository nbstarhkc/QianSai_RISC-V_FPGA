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
 assign arready_s = !ar_cap && !rvalid_s;

 always @(posedge clk) begin
  if(reset) begin
   aw_cap<=0; wcount<=0; ar_cap<=0; rcount<=0;
   bvalid_s<=0; rvalid_s<=0; rlast_r<=0; rdata_r<=0;
   bresp_s<=0; rresp_s<=0;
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

   if(arready_s && m_arvalid) begin
    raddr<=m_araddr; rlen<=m_arlen; rcount<=0; ar_cap<=1;
   end
   if(ar_cap && !rvalid_s) begin
    rdata_r <= getw(raddr + rcount*4);
    rlast_r <= (rcount==rlen);
    rvalid_s<=1;
    if(rcount==rlen) ar_cap<=0; else rcount<=rcount+1;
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
     $display("TIMEOUT op=%0d w=%0d h=%0d state=%0d r_state=%0d w_state=%0d r_buf=%0d w_buf=%0d bv=%0d%0d bb=%0d%0d bbeats=%0d/%0d r_rem=%0d r_rows=%0d r_beats=%0d r_idx=%0d w_beats=%0d w_idx=%0d err=%0d ec=%0d | wvalid=%0d wready=%0d awvalid=%0d aw_cap=%0d bvalid=%0d arvalid=%0d",
      op,w,h,dut.state,dut.r_state,dut.w_state,dut.r_buf,dut.w_buf,
      dut.b_valid[0],dut.b_valid[1],dut.b_busy[0],dut.b_busy[1],dut.b_beats[0],dut.b_beats[1],
      dut.r_remaining,dut.r_rows,dut.r_beats,dut.r_index,dut.w_beats,dut.w_index,dut.error,dut.error_code,
      dut.m_wvalid,dut.m_wready,dut.m_awvalid,aw_cap,dut.m_bvalid,dut.m_arvalid);
     $fatal(1,"blit timeout");
    end
   end
   if(status[2]) begin apb_read(16'h34,ec); $fatal(1,"blit error code %0d",ec); end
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
 localparam SRC2=32'h00150000, DST3=32'h0010FFE0, SRC3=32'h00160000, DST4=32'h00170000;
 // Concurrency witness: a read burst is issued while the write engine is not idle.
 integer overlap_seen=0;
 always @(posedge clk) if(!reset && m_arvalid && dut.w_state!=3'd0) overlap_seen<=1;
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

  if(errors!=0) $fatal(1,"blit_dma test FAILED: %0d mismatches",errors);
  if(overlap_seen==0) $fatal(1,"no read/write overlap observed");
  $display("PASS: blit_dma op1 fill, op2 copy, op3 color-key zero-strobe, op4 alpha read-modify-write over real dst, read/write overlap observed");
  $finish;
 end
 initial begin #5000000;$fatal(1,"simulation timeout");end
endmodule
