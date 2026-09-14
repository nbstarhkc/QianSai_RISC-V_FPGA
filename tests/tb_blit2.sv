// Random stress + performance measurement for blit_dma.
// Stress: random rectangles (op 1/2/3, random strides/keys/burst caps including
// non-power-of-two caps) verified pixel-exact against the golden blend model.
// Perf: prints the cycles register for three representative workloads so v1
// (single FSM) and v2 (dual engine ping-pong) can be compared on the same bench.
`timescale 1ns/1ps
module tb_blit2;
integer errors=0;

reg clk=0; always #5 clk=~clk;
reg reset=1;
reg [15:0] paddr=0;
reg psel=0, penable=0, pwrite=0;
reg [31:0] pwdata=0;
wire [31:0] prdata;
wire pready, pslverr, irq;

wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready;
wire [31:0] wdata; wire [3:0] wstrb; wire wlast, wvalid; reg wready;
reg  [1:0] bresp;   reg bvalid; wire bready;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready;
reg  [31:0] rdata; reg  [1:0] rresp; reg rlast, rvalid; wire rready;

// ---------------- behavioural AXI4 slave over the DDR window ----------------
// 32-bit engine datapath on a 128-bit port: every beat is SIZE=2 and the lane
// rotates with the address, so the slave must place/extract the addressed lane.
localparam NW=32'h300000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction
function automatic [127:0] line128(input [31:0] a);
 reg [31:0] base;
 begin base=a&32'hfffffff0; line128={mem[idx(base+12)],mem[idx(base+8)],mem[idx(base+4)],mem[idx(base)]}; end
endfunction

reg [31:0] waddr_r; reg [7:0] wlen_r, wcnt; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg [1:0] rstate=0; reg rv=0;
reg [7:0] seed=8'h5a;
function automatic bit stall(); begin seed={seed[6:0],seed[7]^seed[5]^seed[3]}; stall=seed[0]; end endfunction

always @(posedge clk) begin
 if(reset) begin
  wactive<=0; wcnt<=0; bvalid<=0; rstate<=0; rv<=0; rcnt<=0;
 end else begin
  if(bvalid && bready) bvalid<=0;
  if(awvalid && awready) begin waddr_r<=awaddr; wlen_r<=awlen; wcnt<=0; wactive<=1; end
  if(wactive && wvalid && wready) begin
   if(wstrb[0]) mem[idx(waddr_r)][7:0]   <= wdata[7:0];
   if(wstrb[1]) mem[idx(waddr_r)][15:8]  <= wdata[15:8];
   if(wstrb[2]) mem[idx(waddr_r)][23:16] <= wdata[23:16];
   if(wstrb[3]) mem[idx(waddr_r)][31:24] <= wdata[31:24];
   waddr_r <= waddr_r+4;
   if(wcnt==wlen_r) begin wactive<=0; bvalid<=1; bresp<=0; end
   else wcnt<=wcnt+1;
  end
  if(rstate==0) begin
   if(arvalid && arready) begin raddr_r<=araddr; rlen_r<=arlen; rcnt<=0; rstate<=1; end
  end else begin
   if(!rv && !stall()) begin rv<=1; rdata<=mem[idx(raddr_r)]; rresp<=0; end
   else if(rv && rready) begin
    rv<=0; raddr_r<=raddr_r+4;
    if(rcnt==rlen_r) rstate<=0; else rcnt<=rcnt+1;
   end
  end
 end
end
assign awready = !wactive && !bvalid;
assign wready  = wactive;
assign arready = (rstate==0);
assign rvalid  = rv;
assign rlast   = rv && (rcnt==rlen_r);

// ---------------- golden blend: identical arithmetic to the RTL ----------------
function automatic [31:0] gold(input [31:0] f, input [31:0] b);
 reg [7:0] a, ia; reg [15:0] s0,s1,s2; reg [7:0] r0,r1,r2;
 begin
  a=f[31:24];
  if(a==8'hff) gold=f;
  else if(a==8'h00) gold=b;
  else begin
   ia=8'hff-a;
   s0=f[23:16]*a + b[23:16]*ia; r0=(s0+(s0>>8)+16'd1)>>8;
   s1=f[15:8]*a  + b[15:8]*ia;  r1=(s1+(s1>>8)+16'd1)>>8;
   s2=f[7:0]*a   + b[7:0]*ia;   r2=(s2+(s2>>8)+16'd1)>>8;
   gold={8'hff,r0,r1,r2};
  end
 end
endfunction

// ---------------- APB helpers ----------------
task wr(input [15:0] a, input [31:0] d);
 begin
  @(negedge clk); paddr=a; pwdata=d; psel=1; pwrite=1; penable=0;
  @(negedge clk); penable=1;
  @(posedge clk);
  @(negedge clk); psel=0; penable=0; pwrite=0;
 end
endtask
task rd(input [15:0] a, output [31:0] d);
 begin
  @(negedge clk); paddr=a; psel=1; pwrite=0; penable=0;
  @(negedge clk); penable=1;
  @(posedge clk); d=prdata;
  @(negedge clk); psel=0; penable=0;
 end
endtask
task wait_done;
 integer t; reg [31:0] st;
 begin
  t=0; st=0;
  while(!st[1] && t<200000) begin rd(16'h04,st); t=t+1; end
  if(!st[1]) begin $display("FAIL: blit timeout (status %h)",st); errors=errors+1; end
  else if(st[2]) begin
   rd(16'h34,st); $display("FAIL: blit error_code %h",st); errors=errors+1;
  end
 end
endtask
task start;
 begin wr(16'h08,1); wait_done; end
endtask

// ---------------- random stress ----------------
integer t,i,x,y;
reg [31:0] w,h,ss,ds,srcA,dstA,opv,key,flags,col,cap,st;
reg [31:0] fgs[0:4095]; reg [31:0] bgs[0:4095];
reg [31:0] rnd;
initial begin
 for(i=0;i<NW;i=i+1) mem[i]=32'hdead_beef;
 #200; reset=0; #50;
 for(t=0;t<60;t=t+1) begin
  rnd=$random;
  w =(rnd%61)+1; rnd=$random; h =(rnd%61)+1;
  rnd=$random; ss=w*4+((rnd%5)*4);
  rnd=$random; ds=w*4+((rnd%5)*4);
  rnd=$random; opv=(rnd%3)+1;
  rnd=$random; key=$random;
  rnd=$random; flags=(rnd%2);
  rnd=$random; col=$random;
  rnd=$random; cap=(rnd%256)+1;
  // regions: dst 0x100000..0x180000, src 0x200000..0x280000 (never overlap)
  rnd=$random;
  dstA=32'h100000 + ((rnd % (32'h60000/4)) * 4);
  rnd=$random;
  srcA=32'h200000 + ((rnd % (32'h60000/4)) * 4);
  // keep the rectangle inside its window (dst_end/src_end bounds)
  if(dstA + (h-1)*ds + w*4 > 32'h180000) dstA=32'h180000 - ((h-1)*ds + w*4);
  if(srcA + (h-1)*ss + w*4 > 32'h280000) srcA=32'h280000 - ((h-1)*ss + w*4);
  dstA=dstA & 32'hfffffffc; srcA=srcA & 32'hfffffffc;

  // snapshot foreground/background for verification
  for(y=0;y<h;y=y+1) for(x=0;x<w;x=x+1) begin
   fgs[y*64+x]=mem[idx(srcA+y*ss+x*4)];
   bgs[y*64+x]=mem[idx(dstA+y*ds+x*4)];
  end

  wr(16'h48,cap);
  wr(16'h0c,opv); wr(16'h10,srcA); wr(16'h14,dstA);
  wr(16'h18,w); wr(16'h1c,h); wr(16'h20,ss); wr(16'h24,ds);
  wr(16'h28,col); wr(16'h40,key); wr(16'h44,flags);
  start;

  if(errors>100) begin $display("too many errors"); $finish; end
  for(y=0;y<h;y=y+1) for(x=0;x<w;x=x+1) begin
   reg [31:0] exp, got, fgp;
   fgp=fgs[y*64+x];
   if(opv==1)      exp=col;
   else if(opv==2) exp=(flags && (fgp[23:0]==key[23:0])) ? bgs[y*64+x] : fgp;
   else            exp=(flags && (fgp[23:0]==key[23:0])) ? bgs[y*64+x] : gold(fgp,bgs[y*64+x]);
   got=mem[idx(dstA+y*ds+x*4)];
   if(got!==exp) begin
    $display("RND op=%0d cap=%0d %0d,%0d got %h exp %h (w=%0d h=%0d ss=%0d ds=%0d)",opv,cap,x,y,got,exp,w,h,ss,ds);
    errors=errors+1;
    if(errors>10) begin $display("too many mismatches"); $finish; end
   end
  end
 end
 $display("== rndstress: errors=%0d",errors);

 // ---------------- performance ----------------
 wr(16'h48,32);
 // 1) full-screen clear (fill 640x480 contiguous)
 wr(16'h0c,1); wr(16'h14,32'h100000); wr(16'h18,640); wr(16'h1c,480); wr(16'h24,2560); wr(16'h28,32'hff202830);
 start; rd(16'h2c,st); $display("PERF fill 640x480       : %0d cycles",st);
 // 2) 64x64 blend
 wr(16'h0c,3); wr(16'h10,32'h200000); wr(16'h14,32'h100000); wr(16'h18,64); wr(16'h1c,64); wr(16'h20,256); wr(16'h24,256);
 start; rd(16'h2c,st); $display("PERF blend 64x64        : %0d cycles",st);
 // 3) 64x64 copy
 wr(16'h0c,2); wr(16'h10,32'h200000); wr(16'h14,32'h100000); wr(16'h18,64); wr(16'h1c,64); wr(16'h20,256); wr(16'h24,256);
 start; rd(16'h2c,st); $display("PERF copy 64x64         : %0d cycles",st);

 if(errors==0) $display("PASS: random stress clean");
 else          $display("FAIL: %0d mismatches",errors);
 $finish;
end

initial begin #400000000; $display("FAIL: global timeout"); $finish; end

blit_dma u(
 .clk(clk),.reset(reset),.ddr_ready(1'b1),
 .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
 .prdata(prdata),.pready(pready),.pslverror(pslverr),.irq(irq),
 .m_awaddr(awaddr),.m_awlen(awlen),.m_awvalid(awvalid),.m_awready(awready),
 .m_wdata(wdata),.m_wstrb(wstrb),.m_wlast(wlast),.m_wvalid(wvalid),.m_wready(wready),
 .m_bresp(bresp),.m_bvalid(bvalid),.m_bready(bready),
 .m_araddr(araddr),.m_arlen(arlen),.m_arvalid(arvalid),.m_arready(arready),
 .m_rdata(rdata),.m_rresp(rresp),.m_rlast(rlast),.m_rvalid(rvalid),.m_rready(rready));
endmodule
