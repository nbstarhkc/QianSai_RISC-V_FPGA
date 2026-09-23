// Verifies blit_dma Fill / Copy / Blend against a software golden model.
// Blend covers per-pixel alpha, the a==0 and a==255 fast paths, and colour-key skipping.
// The keyed pixels carry a NON-ZERO alpha on purpose: with keying off they blend, so the
// keyed checks can only pass if the hardware really suppressed the write.
// The behavioural AXI4 slave applies randomised read stalls.
`timescale 1ns/1ps
module tb_affine;
localparam BG=32'h00200000, SPR=32'h00360000;
localparam KEYV=32'h0000ff00;                       // key compares RGB only
localparam KEYPX=32'hd000ff00;                      // sprite pixel: RGB==KEYV, alpha=0xd0

integer errors=0;

reg clk=0; always #5 clk=~clk;
reg reset=1;
reg [15:0] paddr=0;
reg psel=0, penable=0, pwrite=0;
reg [31:0] pwdata=0;
wire [31:0] prdata;
wire pready, pslverr, irq;

wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready;
wire [31:0] wdata;  wire [3:0] wstrb; wire wlast, wvalid; reg wready;
reg  [1:0] bresp;   reg bvalid; wire bready;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready;
reg  [31:0] rdata;  reg  [1:0] rresp; reg rlast, rvalid; wire rready;

// ---------------- behavioural AXI4 slave over a 3 MiB DDR window ----------------
localparam NW=32'hc00000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction

reg [31:0] waddr_r; reg [7:0] wlen_r, wcnt; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg [1:0] rstate=0; reg rv=0;
reg [7:0] seed=8'h5a;

function automatic bit stall(); begin seed={seed[6:0],seed[7]^seed[5]^seed[3]}; stall=seed[0]; end endfunction

always @(posedge clk) begin
 if(reset) begin
  wactive<=0; wcnt<=0; bvalid<=0; rstate<=0; rv<=0; rcnt<=0;
 end else begin
  // ---- write channel ----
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
  // ---- read channel (random stalls) ----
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
assign awready = !wactive && !bvalid && ws[3];
reg [7:0] ws=8'hb7;
always @(posedge clk) ws<={ws[6:0],ws[7]^ws[5]^ws[4]^ws[3]};
assign wready = wactive && ws[0];
assign arready = (rstate==0) && ws[2];
assign rvalid  = rv;
assign rlast   = rv && (rcnt==rlen_r);

// ---------------- golden model ----------------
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

function automatic [31:0] sprpx(input integer x, input integer y);
 reg [7:0] a, r, g, b;
 begin
  if(x<3||y<3||x>=13||y>=13)      sprpx=32'h00000000;   // alpha 0
  else if(x>=6&&x<10&&y>=6&&y<10) sprpx=KEYPX;          // keyed, alpha 0xd0
  else if(x==4&&y==4)             sprpx=32'hffaabbcc;   // alpha 255 fast path
  else begin
   a=(x+y)*7; r=(x*13)&255; g=(y*11)&255; b=(255-x*11)&255;
   sprpx={(32'(a))<<24}|((32'(r))<<16)|((32'(g))<<8)|32'(b);
  end
 end
endfunction
function automatic [31:0] bgpx(input integer x, input integer y);
 begin
  bgpx=(32'hff<<24)|((32'((x*17)&255))<<16)|((32'((y*17)&255))<<8)|32'(((x+y)*9)&255);
 end
endfunction

// ---------------- APB helpers ----------------
task wr(input [15:0] a, input [31:0] d);
 begin
  @(negedge clk); paddr=a; pwdata=d; psel=1; pwrite=1; penable=0;
  @(negedge clk); penable=1;
  @(posedge clk);
  while(!pready) @(posedge clk);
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
  // status = {.., ddr_ready(b3), error(b2), done(b1), busy(b0)}
  while(!st[1] && t<40000) begin rd(16'h04,st); t=t+1; end
  if(!st[1]) begin $display("FAIL: blit timeout (status %h)",st); errors=errors+1; end
  else if(st[2]) begin
   rd(16'h34,st); $display("FAIL: blit error_code %h",st); errors=errors+1;
  end
 end
endtask
task start;
 begin wr(16'h08,1); wait_done; #40; end
endtask


integer source_reads=0,bg_reads=0,writes=0;
always @(posedge clk)if(!reset)begin
 if(arvalid&&arready)begin
  if(araddr>=32'h00300000)source_reads=source_reads+arlen+1;
  else bg_reads=bg_reads+arlen+1;
  if({1'b0,araddr[11:0]}+((arlen+1)*4)>4096)$fatal(1,"AR page crossing");
 end
 if(awvalid&&awready)begin
  writes=writes+awlen+1;
  if({1'b0,awaddr[11:0]}+((awlen+1)*4)>4096)$fatal(1,"AW page crossing");
 end
 if(wvalid&&wready&&wlast!=(wcnt==wlen_r))$fatal(1,"WLAST");
end
function automatic [31:0] shade(input [31:0] p,t,a);
 integer c,v;reg [31:0] q;
 begin q=0;for(c=0;c<4;c=c+1)begin
 v=((((p>>(c*8))&255)*((t>>(c*8))&255))+((c==3 && a[31])?127:0))/255;
 if(c==3 && a[31] && a[26:24]==5)v=p>>24;
 if(c<3)v=v+((a>>(c*8))&255);
 if(v>255)v=255;q=q|(v<<(c*8));end shade=q;end
endfunction
function automatic [31:0] rr_gold(input [31:0] f,b,input integer op);
 integer c,a,s,d,v;reg [31:0] q;
 begin
 a=f>>24;q=32'hff000000;
 for(c=0;c<3;c=c+1)begin
 s=(f>>(8*c))&255;d=(b>>(8*c))&255;
 case(op)
 3:v=(s*a+d*(255-a)+127)/255;
 4:begin v=d+(s*a+127)/255;if(v>255)v=255;end
 5:v=(s*d+127)/255;
 6:begin v=(s*a+127)/255;if(v<d)v=d;end
 default:v=d;
 endcase
 q=q|(v<<(8*c));
 end
 rr_gold=a==0?b:q;
 end
endfunction
integer cases=0;
// Golden computes destination pixels independently from per-row hardware sampling.
task affine_case(input integer tw,th,dw,dh,u0,v0,du,dv,ru,rv,
 input [31:0] tint,add,source,flags,input integer pattern);
 integer x,y,u,v,before_src,before_bg,before_wr;reg [31:0] p,expected,st;reg [31:0] dst;
 begin
 dst=BG+4080;
 for(y=0;y<dh;y=y+1)for(x=0;x<dw+2;x=x+1)mem[idx(dst+y*2048+x*4)]=bgpx(x,y);
 if(pattern>=0)for(y=0;y<th;y=y+1)for(x=0;x<tw;x=x+1)begin
 p=32'hff000000|((x*47+y*17)&255)<<16|((y*33+x*11)&255)<<8|((x*7+y*43)&255);
 if(pattern==0 && (x<2||y<2||y>=th-2||x==tw-1))p=0;
 if(pattern==1)p=(p&32'hffffff)|(((x*31+y*7)&255)<<24);
 if(pattern==2)p=0;
 if(pattern==3)p=x==0?32'hff8a6814:0;
 mem[idx(source+(y*tw+x)*4)]=p;
 end
 wr('h0c,4);wr('h10,source);wr('h14,dst);wr('h18,dw);wr('h1c,dh);wr('h24,2048);wr('h44,flags);
 wr('h70,(th<<16)|tw);wr('h74,u0);wr('h78,v0);wr('h7c,du);wr('h80,dv);wr('h84,ru);wr('h88,rv);wr('h8c,tint);wr('h90,add);
 before_src=source_reads;before_bg=bg_reads;before_wr=writes;
 rd('h54,st);if(st[0])begin wr('h5c,1);wait_done;end else start;
 for(y=0;y<dh;y=y+1)for(x=0;x<dw+2;x=x+1)begin
 expected=bgpx(x,y);
 if(x<dw)begin
 u=(u0+x*du+y*ru)>>>16;v=(v0+x*dv+y*rv)>>>16;p=0;
 if(add[30])begin
 u=(u0+x*du+y*ru)&4194303;v=(v0+x*dv+y*rv)&2097151;
 if(u<tint[15:0]||u>=4194304-tint[15:0]||v<tint[31:16]||v>=2097152-tint[31:16])p=mem[idx(source)];
 end else if(u>=0&&v>=0&&u<tw&&v<th)p=mem[idx(source+(v*tw+u)*4)];
 if(add[30])expected=gold(p,expected);
 else if(add[31])expected=rr_gold(shade(p,tint,add),expected,add[26:24]);
 else expected=gold(shade(p,tint,add),expected);
 end
 if(mem[idx(dst+y*2048+x*4)]!==expected)begin
 if(errors<12)$display("case %0d %0d,%0d got %h expected %h",cases,x,y,mem[idx(dst+y*2048+x*4)],expected);
 errors=errors+1;
 end
 end
 if(pattern<0&&source_reads!=before_src)$fatal(1,"cache hit read DDR");
 if(pattern==2&&(bg_reads!=before_bg||writes!=before_wr))$fatal(1,"transparent image generated traffic");
 if(pattern==0&&tint[31:24]==255&&!add[31]&&bg_reads!=before_bg)$fatal(1,"binary alpha read background");
 if(errors)$fatal(1,"pixel differences %0d",errors);
 cases=cases+1;
 end
endtask
integer k,old_reads;reg [31:0] st;
initial begin
 #200;reset=0;#50;
 wr('h48,32);
 affine_case(24,16,24,18,0,0,65536,0,0,65536,'hffffffff,0,SPR,256,0);
 affine_case(24,16,16,24,0,15*65536,0,-65536,65536,0,'hffffffff,0,SPR,0,-1);
 affine_case(24,16,48,32,23*65536,0,-32768,0,0,32768,'hffffffff,0,SPR,0,-1);
 affine_case(24,16,31,28,-3*65536,3*65536,55000,-27000,27000,55000,'ha088ff77,'h002033e0,SPR,0,-1);
 affine_case(48,64,130,70,-65536,-65536,32768,12000,-3000,65536,'hfffedecc,'h00010203,'h00800ff0,256,1);
 affine_case(48,64,24,32,0,0,131072,0,0,131072,'hffffffff,0,'h00800ff0,0,-1);
 affine_case(64,64,64,64,0,0,65536,0,0,65536,'hffffffff,0,'h00800ff0,256,0);
 affine_case(64,64,64,64,0,0,65536,0,0,65536,'hffffffff,0,'h00800ff0,256,2);
 wr('h54,1);wr('h48,128);
 for(k=0;k<18;k=k+1)begin
 affine_case(16+k%3*8,24,67,43,-32768,k*10000,20000+k*3300,6500-k*3700,k*1700-7000,91000-k*4300,'h8033ccff,'h000f2080,SPR+k*4096,0,1);
 affine_case(16+k%3*8,24,67,43,-32768,k*10000,20000+k*3300,6500-k*3700,k*1700-7000,91000-k*4300,'h8033ccff,'h000f2080,SPR+k*4096,0,-1);
 end
 // Original rRootage formulas with transparent/opaque/partial texels and global alpha.
 for(k=3;k<=6;k=k+1)begin
 affine_case(16,16,37,26,-32768,10000,30000,-4500,3000,50000,'hffffffff,32'h80000000|(k<<24),SPR,256,0);
 affine_case(16,16,37,26,-32768,10000,30000,-4500,3000,50000,'h85ffffff,32'h80000000|(k<<24),SPR,256,1);
 end
 // Dual sampler (flags[13]): same golden frames, including odd dest widths
 // that leave a single leftover pixel on the last sample issue.
 affine_case(24,16,24,18,0,0,65536,0,0,65536,'hffffffff,0,SPR,256|8192,0);
 affine_case(24,16,31,28,-3*65536,3*65536,55000,-27000,27000,55000,'ha088ff77,'h002033e0,SPR,8192,-1);
 affine_case(16,16,37,26,-32768,10000,30000,-4500,3000,50000,'hffffffff,32'h80000000|(4<<24),SPR,256|8192,0);
 affine_case(48,64,130,70,-65536,-65536,32768,12000,-3000,65536,'hfffedecc,'h00010203,'h00800ff0,256|8192,1);
 // Periodic grid spans multiple wraps and both signs; no destination reads for gaps.
 wr('h54,0);mem[idx(SPR)]=32'hff8a6814;mem[idx(SPR+4)]=0;
 affine_case(2,1,211,71,-97000,803000,119000,-43000,25000,87000,'h81237ab1,'h40000000,SPR,256,3);
 affine_case(2,1,211,71,8189000,-1789000,-119000,43000,-25000,-87000,'h81237ab1,'h40000000,SPR,0,-1);
 // Queue snapshots: submit different transforms without waiting for completion.
 wr('h54,0);wr('h0c,4);wr('h10,SPR);wr('h70,'h00010001);
 mem[idx(SPR)]=32'hffffffff;wr('h44,256);wr('h18,1);wr('h1c,1);wr('h74,0);wr('h78,0);wr('h7c,0);wr('h80,0);wr('h84,0);wr('h88,0);wr('h90,0);
 wr('h54,1);
 for(k=0;k<12;k=k+1)begin wr('h14,BG+k*4);wr('h8c,32'hff000000+k*65536);wr('h5c,1);end
 wait_done;
 for(k=0;k<12;k=k+1)if(mem[idx(BG+k*4)]!==32'hff000000+k*65536)$fatal(1,"snapshot");
 wr('h54,0);wr('h10,'h00cffffc);wr('h70,'h00010002);wr('h08,1);
 repeat(20)@(negedge clk);rd('h04,st);if(!st[2])$fatal(1,"out of app bound accepted");
 wr('h10,SPR);wr('h70,'h00410001);wr('h08,1);
 repeat(20)@(negedge clk);rd('h04,st);if(!st[2])$fatal(1,"invalid texture accepted");
 $display("PASS: affine %0d golden frames, tint/alpha, cache hits/reload, page splits, queue snapshots and bounds",cases);$finish;
end

initial begin #100000000; $fatal(1,"global timeout"); end

blit_queue u(
 .clk(clk),.reset(reset),.ddr_ready(1'b1),
 .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
 .prdata(prdata),.pready(pready),.pslverror(pslverr),.irq(irq),
 .m_awaddr(awaddr),.m_awlen(awlen),.m_awvalid(awvalid),.m_awready(awready),
 .m_wdata(wdata),.m_wstrb(wstrb),.m_wlast(wlast),.m_wvalid(wvalid),.m_wready(wready),
 .m_bresp(bresp),.m_bvalid(bvalid),.m_bready(bready),
 .m_araddr(araddr),.m_arlen(arlen),.m_arvalid(arvalid),.m_arready(arready),
 .m_rdata(rdata),.m_rresp(rresp),.m_rlast(rlast),.m_rvalid(rvalid),.m_rready(rready));
endmodule
