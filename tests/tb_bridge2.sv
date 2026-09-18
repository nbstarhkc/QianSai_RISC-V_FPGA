`timescale 1ns/1ps
// Two-context read test for axi_bridge_128: the engine issues read #2 before
// read #1 finishes; the 128-bit slave accepts up to two outstanding wide bursts
// and returns them in issue order with random gaps. The narrow side must still
// deliver #1 then #2 byte-correct (real SoC advances 16 B/beat regardless of
// size), RLAST on the right beat, and the bridge must genuinely hold two
// contexts at once. Random narrow R backpressure throughout.
module tb_bridge2;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;
reg [7:0] seed=8'h5a;
always @(posedge clk) seed<={seed[6:0],seed[7]^seed[4]^seed[2]};

// engine narrow side (reads only; write side tied off)
reg  [31:0] e_araddr=0; reg [7:0] e_arlen=0; reg e_arvalid=0; wire e_arready;
wire [31:0] e_rdata; wire [1:0] e_rresp; wire e_rlast,e_rvalid; reg e_rready=1;
// SoC wide side
wire [31:0] s_araddr; wire [7:0] s_arlen; wire [2:0] s_arsize; wire s_arvalid; reg s_arready=0;
reg  [127:0] s_rdata=0; reg [1:0] s_rresp=0; reg s_rlast=0,s_rvalid=0; wire s_rready;
// unused write side
wire [31:0] s_awaddr; wire [7:0] s_awlen; wire [2:0] s_awsize; wire s_awvalid;
wire [127:0] s_wdata; wire [15:0] s_wstrb; wire s_wlast,s_wvalid;
wire [1:0] s_bresp; wire s_bvalid;

axi_bridge_128 dut(.clk(clk),.reset(reset),
 .e_fill(1'b0),.e_fill_color(32'b0),
 .e_awaddr(32'b0),.e_awlen(8'b0),.e_awvalid(1'b0),.e_awready(),
 .e_wdata(32'b0),.e_wstrb(4'b0),.e_wlast(1'b0),.e_wvalid(1'b0),.e_wready(),
 .e_bresp(),.e_bvalid(),.e_bready(1'b1),
 .e_araddr(e_araddr),.e_arlen(e_arlen),.e_arvalid(e_arvalid),.e_arready(e_arready),
 .e_rdata(e_rdata),.e_rresp(e_rresp),.e_rlast(e_rlast),.e_rvalid(e_rvalid),.e_rready(e_rready),
 .s_awaddr(s_awaddr),.s_awlen(s_awlen),.s_awsize(s_awsize),.s_awvalid(s_awvalid),.s_awready(1'b0),
 .s_wdata(s_wdata),.s_wstrb(s_wstrb),.s_wlast(s_wlast),.s_wvalid(s_wvalid),.s_wready(1'b0),
 .s_bresp(2'b0),.s_bvalid(1'b0),.s_bready(),
 .s_araddr(s_araddr),.s_arlen(s_arlen),.s_arsize(s_arsize),.s_arvalid(s_arvalid),.s_arready(s_arready),
 .s_rdata(s_rdata),.s_rresp(s_rresp),.s_rlast(s_rlast),.s_rvalid(s_rvalid),.s_rready(s_rready));

// ---- backing store: word w holds 0x10200000+w, laid as bytes ----
localparam NB=65536; reg [7:0] mem[0:NB-1]; integer w,b;
function [127:0] wide_word(input [31:0] byte_a); integer k; reg [31:0] pw;
 begin
  for(k=0;k<16;k=k+1) wide_word[k*8 +: 8]=mem[byte_a[15:0]+k];
 end
endfunction

// ---- slave: 2 outstanding wide bursts, FIFO order, registered arready/rvalid
localparam QD=4;
reg [31:0] q_a[0:QD-1]; reg [8:0] q_n[0:QD-1]; integer qh,qt,qn;
wire ar_take=s_arvalid&&s_arready;
always @(posedge clk)
 s_arready <= (reset===1'b0) && ((qn+(ar_take?1:0))<2) && (seed[3:0]!=4'b1111);
reg sending; reg [31:0] c_a; reg [8:0] c_left;   // left = words still to emit
always @* begin
 s_rdata = sending ? wide_word(c_a) : 128'b0;
 s_rlast = s_rvalid && (c_left==1);
end
always @(posedge clk) begin
 if(reset) begin qh<=0;qt<=0;qn<=0;sending<=0;c_a<=0;c_left<=0;s_rvalid<=0; end
 else begin
  if(ar_take) begin q_a[qt]<=s_araddr;q_n[qt]<={1'b0,s_arlen}+9'd1;qt<=(qt+1)%QD;end
  qn<=qn+(ar_take?1:0)-((sending&&s_rvalid&&s_rready&&c_left==1)?1:0);
  if(!sending) begin
   s_rvalid<=0;
   if(qn>0 && seed[2:0]!=3'b000) begin c_a<=q_a[qh];c_left<=q_n[qh];sending<=1;end
  end else begin
   s_rvalid<=1;
   if(s_rvalid&&s_rready) begin
    if(c_left==1) begin sending<=0;s_rvalid<=0;qh<=(qh+1)%QD;end
    else begin c_left<=c_left-9'd1;c_a<=c_a+32'd16;end
   end
  end
 end
end

// issue one narrow read and return received-beat count via caller checks
// Drive on negedge and drop valid on the negedge after exactly one accepted
// posedge: holding valid across a second posedge re-handshakes the same request
// and double-allocates a context (a real master deasserts on the AR handshake).
task automatic issue(input [31:0] a, input [7:0] len);
 begin
  @(negedge clk); e_araddr=a;e_arlen=len;e_arvalid=1;
  while(!(e_arvalid&&e_arready)) @(negedge clk);
  @(negedge clk); e_arvalid=0;
 end
endtask

integer iter, off, n1, n2, got, saw2;
reg [31:0] a1,a2;
task automatic collect(input integer nbeats, input [31:0] base, input integer tag);
 integer k;
 begin
  k=0;
  while(k<nbeats) begin
   @(posedge clk); e_rready = (seed[1:0]!=2'b00);
   if(e_rvalid&&e_rready) begin
    if(e_rdata !== (32'h10200000+(base>>2)+k)) begin
     $display("ERR tag%0d beat%0d got %h want %h",tag,k,e_rdata,32'h10200000+(base>>2)+k);errors=errors+1;end
    if(e_rlast !== (k==nbeats-1)) begin $display("ERR tag%0d RLAST beat%0d/%0d",tag,k,nbeats);errors=errors+1;end
    if(e_rresp!=0) begin $display("ERR tag%0d rresp %0d",tag,e_rresp);errors=errors+1;end
    k=k+1;
   end
  end
 end
endtask

always @(posedge clk) if(dut.qn==2) saw2=1;
// Genuine upstream overlap: the slave must at some point hold TWO accepted wide
// bursts at once. If the bridge only issues the second wide AR after the head
// retires, the slave's own outstanding count never reaches two.
integer saw_wide2=0;
always @(posedge clk) if(qn==2) saw_wide2=1;

initial begin
 reg [31:0] pv;
 for(w=0;w<NB/4;w=w+1) begin pv=32'h10200000+w; for(b=0;b<4;b=b+1) mem[w*4+b]=pv[b*8+:8];end
 saw2=0;
 repeat(6) @(posedge clk); reset=0; repeat(3) @(posedge clk);
 for(iter=0;iter<400;iter=iter+1) begin
  off=(iter%4)*4; n1=1+(iter%64); n2=1+((iter*7)%96);
  a1=512+off; a2=4096+off;
  // issue both back to back BEFORE collecting either -> forces two contexts;
  // the single engine R stream is in-order, so collect #1 then #2 sequentially
  issue(a1,n1[7:0]-8'd1);
  issue(a2,n2[7:0]-8'd1);
  collect(n1,a1,1);
  collect(n2,a2,2);
  while(dut.qn!=0) @(posedge clk);
  repeat(2) @(posedge clk);
 end
 e_rready=1;
 if(!saw2) begin $display("ERR never overlapped two contexts");errors=errors+1;end
 if(!saw_wide2) begin $display("ERR second wide AR never issued before head retired");errors=errors+1;end
 if(errors==0) $display("TB_BRIDGE2_PASS (two-context + two wide bursts overlap observed)");
 else $display("TB_BRIDGE2_FAIL errors=%0d",errors);
 $finish;
end
initial begin #5000000; $display("TB_BRIDGE2_TIMEOUT errors=%0d qn=%0d",errors,dut.qn);$finish;end
endmodule
