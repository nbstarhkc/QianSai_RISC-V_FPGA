// Verifies blit_dma Fill / Copy / Blend against a software golden model.
// Blend covers per-pixel alpha, the a==0 and a==255 fast paths, and colour-key skipping.
// The keyed pixels carry a NON-ZERO alpha on purpose: with keying off they blend, so the
// keyed checks can only pass if the hardware really suppressed the write.
// The behavioural AXI4 slave applies randomised read stalls.
`timescale 1ns/1ps
module tb_queue;
localparam BG=32'h00200000, SPR=32'h00360000;
localparam KEYV=32'h0000ff00;                       // key compares RGB only
localparam KEYPX=32'hd000ff00;                      // sprite pixel: RGB==KEYV, alpha=0xd0

integer errors=0;
integer apb_wait_cycles=0;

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
localparam NW=32'h300000/4;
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
assign awready = !wactive && !bvalid;
reg [7:0] ws=8'hb7;
always @(posedge clk) ws<={ws[6:0],ws[7]^ws[5]^ws[4]^ws[3]};
assign wready = wactive && ws[0];
assign arready = (rstate==0);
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
  while(!pready) begin apb_wait_cycles=apb_wait_cycles+1; @(posedge clk); end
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

integer i,x,y; reg [31:0] exp, got, fgp;
integer px_off, cy;

task init_mem;
 begin
  for(i=0;i<NW;i=i+1) mem[i]=32'hdead_beef;
  for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) mem[idx(BG+y*256+x*4)]=bgpx(x,y);
  for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) mem[idx(SPR+y*64+x*4)]=sprpx(x,y);
 end
endtask
task rebuild_bg;
 begin for(y=0;y<16;y=y+1) for(x=0;x<32;x=x+1) mem[idx(BG+y*256+x*4)]=bgpx(x,y); end
endtask

initial begin
 init_mem;
 #200; reset=0; #50;

 // ---- 1) Solid Fill ----
 wr(16'h0c,1); wr(16'h14,BG+64*4); wr(16'h18,8); wr(16'h1c,2);
 wr(16'h24,256); wr(16'h28,32'hff112233); start;
 for(y=0;y<2;y=y+1) for(x=0;x<8;x=x+1) begin
  got=mem[idx(BG+64*4+y*256+x*4)];
  if(got!==32'hff112233) begin $display("FILL bad %0d,%0d %h",x,y,got); errors=errors+1; end
 end
 $display("== fill   : errors=%0d",errors);

 // ---- 2) Block Copy ----
 wr(16'h0c,2); wr(16'h10,SPR); wr(16'h14,BG); wr(16'h18,16); wr(16'h1c,16);
 wr(16'h20,64); wr(16'h24,256); start;
 for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
  got=mem[idx(BG+y*256+x*4)];
  if(got!==sprpx(x,y)) begin $display("COPY bad %0d,%0d %h exp %h",x,y,got,sprpx(x,y)); errors=errors+1; end
 end
 $display("== copy   : errors=%0d",errors);

 // ---- 3) Blend WITH colour key ----
 rebuild_bg;
 wr(16'h40,KEYV); wr(16'h44,1);
 wr(16'h0c,3); wr(16'h10,SPR); wr(16'h14,BG); wr(16'h18,16); wr(16'h1c,16);
 wr(16'h20,64); wr(16'h24,256); start;
 for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
  fgp=sprpx(x,y);
  if(fgp[23:0]==KEYV[23:0]) exp=bgpx(x,y);             // suppressed write
  else                      exp=gold(fgp,bgpx(x,y));
  got=mem[idx(BG+y*256+x*4)];
  if(got!==exp) begin
   $display("BLEND bad %0d,%0d got %h exp %h fg %h",x,y,got,exp,fgp);
   errors=errors+1; if(errors>5) begin $display("too many"); $finish; end
  end
 end
 $display("== blend  : errors=%0d",errors);

 // ---- 4) Blend WITHOUT key: the hole must now blend (proves keying was active) ----
 rebuild_bg;
 wr(16'h44,0);
 wr(16'h0c,3); wr(16'h10,SPR); wr(16'h14,BG); wr(16'h18,16); wr(16'h1c,16);
 wr(16'h20,64); wr(16'h24,256); start;
 for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
  exp=gold(sprpx(x,y),bgpx(x,y));
  got=mem[idx(BG+y*256+x*4)];
  if(got!==exp) begin $display("NOKEY bad %0d,%0d got %h exp %h",x,y,got,exp); errors=errors+1; end
 end
 $display("== nokey  : errors=%0d",errors);

 // ---- 5) Wide 32-word bursts (exercises beats=32, the new FIFO width) ----
 rebuild_bg;
 // copy a 32x4 block: ss=128 -> 32 words per row, so each row is one 32-beat burst
 wr(16'h0c,2); wr(16'h10,SPR); wr(16'h14,BG); wr(16'h18,32); wr(16'h1c,4);
 wr(16'h20,128); wr(16'h24,256); start;
 for(y=0;y<4;y=y+1) for(x=0;x<32;x=x+1) begin
  got=mem[idx(BG+y*256+x*4)];
  exp=mem[idx(SPR+y*128+x*4)];
  if(got!==exp) begin $display("WCOPY bad %0d,%0d got %h exp %h",x,y,got,exp); errors=errors+1; end
 end
 $display("== widecpy: errors=%0d",errors);

 // ---- 6) Wide 32-word blend with colour key ----
 rebuild_bg;
 wr(16'h40,KEYV); wr(16'h44,1);
 wr(16'h0c,3); wr(16'h10,SPR); wr(16'h14,BG); wr(16'h18,32); wr(16'h1c,4);
 wr(16'h20,128); wr(16'h24,256); start;
 for(y=0;y<4;y=y+1) for(x=0;x<32;x=x+1) begin
  fgp=mem[idx(SPR+y*128+x*4)];
  if(fgp[23:0]==KEYV[23:0]) exp=bgpx(x,y);
  else                      exp=gold(fgp,bgpx(x,y));
  got=mem[idx(BG+y*256+x*4)];
  if(got!==exp) begin $display("WBLEND bad %0d,%0d got %h exp %h",x,y,got,exp); errors=errors+1; end
 end
 $display("== wideblend: errors=%0d",errors);

 // ---- 7) Full-width contiguous fill: exercises the long-burst path (beats up to 256) ----
 // stride == width*4 makes the engine treat the rectangle as one contiguous run, so this
 // covers the 256-beat chunking and the 4 KB walk that the game's clear-screen uses.
 wr(16'h0c,1); wr(16'h14,BG); wr(16'h18,256); wr(16'h1c,8);
 wr(16'h24,256*4); wr(16'h28,32'hff556677); start;
 for(y=0;y<8;y=y+1) for(x=0;x<256;x=x+1) begin
  got=mem[idx(BG+y*1024+x*4)];
  if(got!==32'hff556677) begin $display("LONGFILL bad %0d,%0d %h",x,y,got); errors=errors+1; end
 end
 $display("== longfill: errors=%0d",errors);

 // ---- 8) Non-contiguous fill must still honour per-row stride ----
 for(y=0;y<6;y=y+1) for(x=0;x<8;x=x+1) mem[idx(BG+y*256+x*4)]=32'hdead_beef;
 wr(16'h0c,1); wr(16'h14,BG); wr(16'h18,4); wr(16'h1c,6);
 wr(16'h24,256); wr(16'h28,32'hff00ff00); start;
 for(y=0;y<6;y=y+1) for(x=0;x<8;x=x+1) begin
  got=mem[idx(BG+y*256+x*4)];
  if(x<4) begin if(got!==32'hff00ff00) begin $display("STRIDEFILL bad %0d,%0d %h",x,y,got); errors=errors+1; end end
  else    begin if(got!==32'hdead_beef) begin $display("STRIDEFILL overran %0d,%0d %h",x,y,got); errors=errors+1; end end
 end
 $display("== stridefill: errors=%0d",errors);

 // ---- 9) Page-boundary crossing destination (the board artifact geometry) ----
 // A 32-word row written at a destination whose row straddles a 4 KiB page, with
 // the source (sprite ROM, 4 KiB aligned) NOT straddling one. The engine splits
 // the row at the destination page edge, so this exercises the split path that
 // every other case here avoids. Source and expected are compared per pixel.
 begin
  // source rows never cross a page: 32 words at 256 B stride from a page-aligned
  // base, so only the DESTINATION side straddles the 4 KiB edge.
  for(y=0;y<32;y=y+1) for(x=0;x<32;x=x+1)
   mem[idx(SPR+y*256+x*4)] = sprpx(x,y);
  for(px_off=0;px_off<16;px_off=px_off+1) begin
   cy = 3840+px_off*16;                 // page offset 3840..4080: row crosses 4K
   for(y=0;y<32;y=y+1) for(x=0;x<32;x=x+1)
    mem[idx(BG+cy+y*256+x*4)] = 32'hff223344;
   wr(16'h0c,2);                        // copy
   wr(16'h10,SPR); wr(16'h14,BG+cy);
   wr(16'h18,32); wr(16'h1c,32);
   wr(16'h20,256); wr(16'h24,256);
   wr(16'h44,0);                        // keying OFF: 0x44 persists across cases,
                                        // and sprpx has a keyed 4x4 block which
                                        // would otherwise be correctly skipped
   start;
   for(y=0;y<32;y=y+1) for(x=0;x<32;x=x+1) begin
    got=mem[idx(BG+cy+y*256+x*4)];
    if(got!==sprpx(x,y)) begin
     if(errors<10) $display("PAGECROSS off=%0d bad %0d,%0d got %h exp %h",px_off,x,y,got,sprpx(x,y));
     errors=errors+1;
    end
   end
  end
  $display("== pagecross: errors=%0d",errors);
 end


 // Queue order, snapshot isolation, wraparound and read-after-write dependencies.
 wr(16'h54,1);
 wr(16'h44,0); wr(16'h48,128);
 wr(16'h18,16); wr(16'h1c,16); wr(16'h20,64); wr(16'h24,64);
 for(cy=0;cy<48;cy=cy+1) begin
  got=16;
  while(got[4:0]>=16) rd(16'h58,got);
  wr(16'h0c,1); wr(16'h14,BG); wr(16'h28,32'hff000000+cy); wr(16'h5c,1);
  got=16;
  while(got[4:0]>=16) rd(16'h58,got);
  wr(16'h0c,2); wr(16'h10,BG); wr(16'h14,SPR+cy*1024); wr(16'h5c,1);
 end
 wait_done;
 for(cy=0;cy<48;cy=cy+1) for(i=0;i<256;i=i+1)
  if(mem[idx(SPR+cy*1024+i*4)] !== 32'hff000000+cy) errors=errors+1;
 rd(16'h64,got); if(got!=96) errors=errors+1;
 rd(16'h60,got); if(got==0) errors=errors+1;
 wr(16'h54,0); rd(16'h54,got); if(got!=0) errors=errors+1;
 // Back-to-back one-pixel snapshots force APB submit backpressure while the
 // narrow RAM serializer is busy. Staging may change during that serialization.
 wr(16'h54,1);wr(16'h0c,1);wr(16'h18,1);wr(16'h1c,1);wr(16'h24,64);
 for(cy=0;cy<40;cy=cy+1)begin
  wr(16'h14,BG+cy*4);wr(16'h28,32'hffa00000+cy);wr(16'h5c,1);
  if(cy==0)begin
   rd(16'h04,got);if(!got[0]||got[1])$fatal(1,"packing falsely reported complete");
  end
 end
 wait_done;
 for(cy=0;cy<40;cy=cy+1)if(mem[idx(BG+cy*4)]!==32'hffa00000+cy)$fatal(1,"serialized snapshot/wrap failed");
 if(apb_wait_cycles==0)$fatal(1,"APB wait not exercised");
 $display("== serialized snapshots: 40 commands, APB wait cycles=%0d",apb_wait_cycles);
 wr(16'h54,0);
 // A malformed command latches its error and stops following descriptors.
 wr(16'h54,1); wr(16'h0c,1); wr(16'h18,0); wr(16'h5c,1);
 repeat(80) @(negedge clk);
 rd(16'h58,got); if(!got[9]) errors=errors+1;
 rd(16'h68,got); if(got==0) errors=errors+1;
 $display("== queue ordered/snapshot/wrap/fault: errors=%0d",errors);

 // Reset at each position in the 20-word serializer. No partial descriptor
 // may survive; the next command must use only its own configuration words.
 for(cy=0;cy<20;cy=cy+1)begin
  @(negedge clk);reset=1;repeat(3)@(negedge clk);reset=0;
  mem[idx(BG)]=32'hff102030;
  wr(16'h54,1);wr(16'h0c,1);wr(16'h14,BG);wr(16'h18,1);wr(16'h1c,1);
  wr(16'h24,64);wr(16'h28,32'hffbadbad);wr(16'h5c,1);
  repeat(cy)@(negedge clk);
  reset=1;repeat(3)@(negedge clk);reset=0;
  repeat(30)@(negedge clk);
  rd(16'h54,got);if(got!=0)$fatal(1,"reset did not disable queue");
  rd(16'h58,got);if(got!=0)$fatal(1,"reset left a partial descriptor");
  if(mem[idx(BG)]!==32'hff102030)$fatal(1,"reset descriptor wrote pixels");
  wr(16'h54,1);wr(16'h0c,1);wr(16'h14,BG);wr(16'h18,1);wr(16'h1c,1);
  wr(16'h24,64);wr(16'h28,32'hff123400+cy);wr(16'h5c,1);wait_done;
  if(mem[idx(BG)]!==32'hff123400+cy)$fatal(1,"post-reset snapshot failed");
  rd(16'h64,got);if(got!=1)$fatal(1,"post-reset completion count");
 end
 $display("== serializer reset/restart: 20 positions passed");

 if(errors==0) $display("PASS: fill/copy/blend/colorkey all match golden model");
 else $fatal(1,"FAIL: %0d mismatches",errors);
 $finish;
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
 .m_rdata(rdata),.m_rresp(rresp),.m_rlast(rlast),.m_rvalid(rvalid),.m_rready(rready),
 .f_araddr(),.f_arlen(),.f_arsize(),.f_arvalid(),.f_arready(1'b0),
 .f_rdata(128'h0),.f_rresp(2'b0),.f_rlast(1'b0),.f_rvalid(1'b0),.f_rready());
endmodule
