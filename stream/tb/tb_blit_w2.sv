// tb_blit_w2.sv — blit_dma_w2 fill/copy/blend/key vs software golden model.
// 64-bit pair write path: awlen counts 32-bit pixels; each W beat carries 1 or 2
// pixels (wstrb[7:4]==0 → single; high nibble 4'h8 → pair with upper suppressed).
`timescale 1ns/1ps
`include "stream/rtl/blit_dma_w2.v"
module tb_blit_w2;
localparam BG=32'h00200000, SPR=32'h00360000;
localparam KEYV=32'h0000ff00;
localparam KEYPX=32'hd000ff00;

integer errors=0;

reg clk=0; always #5 clk=~clk;
reg reset=1;
reg [15:0] paddr=0;
reg psel=0, penable=0, pwrite=0;
reg [31:0] pwdata=0;
wire [31:0] prdata;
wire pready, pslverr, irq;
wire m_wready_int = wready;

wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready;
wire [63:0] wdata;  wire [7:0] wstrb; wire wlast, wvalid; reg wready;
reg  [1:0] bresp;   reg bvalid; wire bready;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready;
reg  [63:0] rdata;  reg  [1:0] rresp; reg rlast, rvalid; wire rready;

// ---------------- behavioural AXI4 slave over a 3 MiB DDR window ----------------
localparam NW=32'h300000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction

reg [31:0] waddr_r; reg [8:0] wpx_left; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg [1:0] rstate=0; reg rv=0;
reg [7:0] seed=8'h5a;

function automatic bit stall(); begin seed={seed[6:0],seed[7]^seed[5]^seed[3]}; stall=seed[0]; end endfunction

task automatic put_px(input [31:0] a, input [31:0] p, input [3:0] be);
begin
 if(be[0]) mem[idx(a)][7:0]   = p[7:0];
 if(be[1]) mem[idx(a)][15:8]  = p[15:8];
 if(be[2]) mem[idx(a)][23:16] = p[23:16];
 if(be[3]) mem[idx(a)][31:24] = p[31:24];
end
endtask

always @(posedge clk) begin
 if(reset) begin
  wactive<=0; wpx_left<=0; bvalid<=0; rstate<=0; rv<=0; rcnt<=0;
 end else begin
  if(bvalid && bready) bvalid<=0;
  if(awvalid && awready) begin
   waddr_r<=awaddr; wpx_left<={1'b0,awlen}+9'd1; wactive<=1;
  end
  if(wactive && wvalid && wready) begin
   if(wstrb[7:4]!=4'b0 && wpx_left>1) begin
    put_px(waddr_r, wdata[31:0], wstrb[3:0]);
    put_px(waddr_r+4, wdata[63:32], (wstrb[7:4]==4'h8) ? 4'h0 : wstrb[7:4]);
    waddr_r <= waddr_r+8;
    wpx_left <= wpx_left-2;
   end else begin
    put_px(waddr_r, wdata[31:0], wstrb[3:0]);
    waddr_r <= waddr_r+4;
    wpx_left <= wpx_left-1;
   end
   if(wpx_left<=2 && ((wstrb[7:4]!=4'b0) || wpx_left<=1)) begin
    wactive<=0; bvalid<=1; bresp<=0;
   end
  end
  if(rstate==0) begin
   if(arvalid && arready) begin raddr_r<=araddr; rlen_r<=arlen; rcnt<=0; rstate<=1; end
  end else begin
   if(!rv && !stall()) begin rv<=1; rdata<={mem[idx(raddr_r)+(rd_pair?1:0)],mem[idx(raddr_r)]}; rresp<=0; end
   else if(rv && rready) begin
    rv<=0; raddr_r<=raddr_r+(rd_pair?8:4);
    if(rcnt+(rd_pair?1:0)>=rlen_r) rstate<=0; else rcnt<=rcnt+(rd_pair?2:1);
   end
  end
 end
end
assign awready = !wactive && !bvalid;
assign wready  = wactive;
assign arready = (rstate==0);
assign rvalid  = rv;
assign rlast   = rv && (rcnt+(rd_pair?8'd1:8'd0)==rlen_r);
wire rd_pair = (raddr_r[3:2]!=2'd3) && (rcnt+8'd1 <= rlen_r);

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
  if(x<3||y<3||x>=13||y>=13)      sprpx=32'h00000000;
  else if(x>=6&&x<10&&y>=6&&y<10) sprpx=KEYPX;
  else if(x==4&&y==4)             sprpx=32'hffaabbcc;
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
  while(!st[1] && t<4000) begin rd(16'h04,st); t=t+1; end
  if(!st[1]) begin
   $display("FAIL: blit timeout (status %h) w_state=%0d r_state=%0d w_index=%0d w_beats=%0d r_index=%0d r_beats=%0d",
    st, u.w_state, u.r_state, u.w_index, u.w_beats, u.r_index, u.r_beats);
   $display("  op_in_valid=%b op_in_ready=%b op_out_valid=%b op_out_last=%b m_wready=%b pair_en1=%b",
    u.op_in_valid, u.op_in_ready, u.op_out_valid, u.op_out_last, m_wready_int, u.pair_en1);
   errors=errors+1;
  end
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

 wr(16'h0c,1); wr(16'h14,BG+64*4); wr(16'h18,8); wr(16'h1c,2);
 wr(16'h24,256); wr(16'h28,32'hff112233); start;
 for(y=0;y<2;y=y+1) for(x=0;x<8;x=x+1) begin
  got=mem[idx(BG+64*4+y*256+x*4)];
  if(got!==32'hff112233) begin $display("FILL bad %0d,%0d %h",x,y,got); errors=errors+1; end
 end
 $display("== fill   : errors=%0d",errors);

 wr(16'h0c,1); wr(16'h14,BG+80*4); wr(16'h18,5); wr(16'h1c,1);
 wr(16'h24,256); wr(16'h28,32'hff445566); start;
 for(x=0;x<5;x=x+1) begin
  got=mem[idx(BG+80*4+x*4)];
  if(got!==32'hff445566) begin $display("FILL-odd bad %0d %h",x,got); errors=errors+1; end
 end
 got=mem[idx(BG+80*4+5*4)];
 if(got===32'hff445566) begin $display("FILL-odd overran"); errors=errors+1; end
 $display("== fillodd: errors=%0d",errors);

 wr(16'h0c,2); wr(16'h10,SPR); wr(16'h14,BG); wr(16'h18,16); wr(16'h1c,16);
 wr(16'h20,64); wr(16'h24,256); start;
 for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
  got=mem[idx(BG+y*256+x*4)];
  if(got!==sprpx(x,y)) begin $display("COPY bad %0d,%0d %h exp %h",x,y,got,sprpx(x,y)); errors=errors+1; end
 end
 $display("== copy   : errors=%0d",errors);

 wr(16'h0c,2); wr(16'h10,SPR); wr(16'h14,BG+32*4); wr(16'h18,7); wr(16'h1c,4);
 wr(16'h20,64); wr(16'h24,256); start;
 for(y=0;y<4;y=y+1) for(x=0;x<7;x=x+1) begin
  got=mem[idx(BG+32*4+y*256+x*4)];
  if(got!==sprpx(x,y)) begin $display("COPY-odd bad %0d,%0d %h exp %h",x,y,got,sprpx(x,y)); errors=errors+1; end
 end
 $display("== copyodd: errors=%0d",errors);

 rebuild_bg;
 wr(16'h40,KEYV); wr(16'h44,1);
 wr(16'h0c,3); wr(16'h10,SPR); wr(16'h14,BG); wr(16'h18,16); wr(16'h1c,16);
 wr(16'h20,64); wr(16'h24,256); start;
 for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
  fgp=sprpx(x,y);
  if(fgp[23:0]==KEYV[23:0]) exp=bgpx(x,y);
  else                      exp=gold(fgp,bgpx(x,y));
  got=mem[idx(BG+y*256+x*4)];
  if(got!==exp) begin
   $display("BLEND bad %0d,%0d got %h exp %h fg %h",x,y,got,exp,fgp);
   errors=errors+1; if(errors>8) begin $display("too many"); $finish; end
  end
 end
 $display("== blend  : errors=%0d",errors);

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

 rebuild_bg;
 wr(16'h0c,2); wr(16'h10,SPR); wr(16'h14,BG); wr(16'h18,32); wr(16'h1c,4);
 wr(16'h20,128); wr(16'h24,256); start;
 for(y=0;y<4;y=y+1) for(x=0;x<32;x=x+1) begin
  got=mem[idx(BG+y*256+x*4)];
  exp=mem[idx(SPR+y*128+x*4)];
  if(got!==exp) begin $display("WCOPY bad %0d,%0d got %h exp %h",x,y,got,exp); errors=errors+1; end
 end
 $display("== widecpy: errors=%0d",errors);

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

 wr(16'h0c,1); wr(16'h14,BG); wr(16'h18,256); wr(16'h1c,8);
 wr(16'h24,256*4); wr(16'h28,32'hff556677); start;
 for(y=0;y<8;y=y+1) for(x=0;x<256;x=x+1) begin
  got=mem[idx(BG+y*1024+x*4)];
  if(got!==32'hff556677) begin $display("LONGFILL bad %0d,%0d %h",x,y,got); errors=errors+1; end
 end
 $display("== longfill: errors=%0d",errors);

 for(y=0;y<6;y=y+1) for(x=0;x<8;x=x+1) mem[idx(BG+y*256+x*4)]=32'hdead_beef;
 wr(16'h0c,1); wr(16'h14,BG); wr(16'h18,4); wr(16'h1c,6);
 wr(16'h24,256); wr(16'h28,32'hff00ff00); start;
 for(y=0;y<6;y=y+1) for(x=0;x<8;x=x+1) begin
  got=mem[idx(BG+y*256+x*4)];
  if(x<4) begin if(got!==32'hff00ff00) begin $display("STRIDEFILL bad %0d,%0d %h",x,y,got); errors=errors+1; end end
  else    begin if(got!==32'hdead_beef) begin $display("STRIDEFILL overran %0d,%0d %h",x,y,got); errors=errors+1; end end
 end
 $display("== stridefill: errors=%0d",errors);

 begin
  for(y=0;y<32;y=y+1) for(x=0;x<32;x=x+1)
   mem[idx(SPR+y*256+x*4)] = sprpx(x,y);
  for(px_off=0;px_off<4;px_off=px_off+1) begin
   cy = 3840+px_off*64;
   for(y=0;y<32;y=y+1) for(x=0;x<32;x=x+1)
    mem[idx(BG+cy+y*256+x*4)] = 32'hff223344;
   wr(16'h0c,2);
   wr(16'h10,SPR); wr(16'h14,BG+cy);
   wr(16'h18,32); wr(16'h1c,32);
   wr(16'h20,256); wr(16'h24,256);
   wr(16'h44,0);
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

 wr(16'h0c,1); wr(16'h14,BG+100*4); wr(16'h18,1); wr(16'h1c,1);
 wr(16'h24,256); wr(16'h28,32'haabbccdd); start;
 got=mem[idx(BG+100*4)];
 if(got!==32'haabbccdd) begin $display("FILL1 bad %h",got); errors=errors+1; end
 $display("== fill1  : errors=%0d",errors);

 // ---- AFFINE golden: 16x16 连续纹理 1:1，tint=white add=0 ----
 // 纹理必须连续（cache 装载 w*h 连续字）；dst 区先铺背景；alpha=0 采样不写回。
 begin
  integer ax, ay;
  for(ay=0;ay<16;ay=ay+1) for(ax=0;ax<16;ax=ax+1) mem[idx(32'h00370000+ (ay*16+ax)*4)]=sprpx(ax,ay);
  for(ay=0;ay<18;ay=ay+1) for(ax=0;ax<18;ax=ax+1) mem[idx(BG+(40+ay)*256+(40+ax)*4)]=bgpx(ax,ay);
 end
 wr(16'h44,32'd30720);   /* flag14=eager */
 wr(16'h0c,4); wr(16'h10,32'h00370000); wr(16'h14,BG+40*256+40*4); wr(16'h18,16); wr(16'h1c,16);
 wr(16'h20,64); wr(16'h24,256); wr(16'h48,128);
 wr(16'h70,(16<<16)|16); wr(16'h74,32'd32768); wr(16'h78,32'd32768);
 wr(16'h7c,32'd65536); wr(16'h80,0); wr(16'h84,0); wr(16'h88,32'd65536);
 wr(16'h8c,32'hffffffff); wr(16'h90,0);
 start;
 for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
  fgp=sprpx(x,y);
  exp=gold(fgp,bgpx(x,y));
  got=mem[idx(BG+(40+y)*256+(40+x)*4)];
  if(got!==exp) begin
   $display("AFFINE bad %0d,%0d got %h exp %h fg %h",x,y,got,exp,fgp);
   errors=errors+1; if(errors>8) begin $display("too many"); $finish; end
  end
 end
 $display("== affine : errors=%0d",errors);
 // ---- AFFINE 错位起点（奇数 x → 读起点 4-mod-8 → 单字拍）+ 大纹理 ----
 begin
  integer ax, ay, tt;
  for(tt=0;tt<2;tt=tt+1) begin
   for(ay=0;ay<16;ay=ay+1) for(ax=0;ax<16;ax=ax+1) mem[idx(32'h00370000+(tt*1024)+(ay*16+ax)*4)]=sprpx(ax,ay);
   for(ay=0;ay<18;ay=ay+1) for(ax=0;ax<20;ax=ax+1) mem[idx(BG+(60+ay)*256+(40+ax)*4)]=bgpx(ax,ay);
   wr(16'h44,32'd30720);   /* flag14=eager */
   wr(16'h0c,4); wr(16'h10,32'h00370000+tt*1024);
   wr(16'h14,BG+(60)*256+(41+tt)*4); wr(16'h18,16); wr(16'h1c,16);
   wr(16'h20,64); wr(16'h24,256); wr(16'h48,128);
   wr(16'h70,(16<<16)|16); wr(16'h74,32'd32768); wr(16'h78,32'd32768);
   wr(16'h7c,32'd65536); wr(16'h80,0); wr(16'h84,0); wr(16'h88,32'd65536);
   wr(16'h8c,32'hffffffff); wr(16'h90,0);
   start;
   for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) begin
    fgp=sprpx(x,y);
    exp=gold(fgp,bgpx(x+1+tt,y));
    got=mem[idx(BG+(60+y)*256+(41+tt+x)*4)];
    if(got!==exp) begin
     $display("AFFINE-odd%0d bad %0d,%0d got %h exp %h fg %h",tt,x,y,got,exp,fgp);
     errors=errors+1; if(errors>8) begin $display("too many"); $finish; end
    end
   end
  end
 end
 $display("== affine-odd : errors=%0d",errors);
 // ---- 大纹理路径（48x48=2304px > 1024 → large tile）+ 4K 边界切分 ----
 begin
  integer ax, ay;
  for(ay=0;ay<48;ay=ay+1) for(ax=0;ax<48;ax=ax+1) mem[idx(32'h00380000+(ay*48+ax)*4)]=sprpx(ax%16,ay%16);
  for(ay=0;ay<50;ay=ay+1) for(ax=0;ax<50;ax=ax+1) mem[idx(BG+(120+ay)*256+(100+ax)*4)]=bgpx(ax%16,ay%16);
  wr(16'h44,32'd14336);
  wr(16'h0c,4); wr(16'h10,32'h00380000); wr(16'h14,BG+120*256+100*4); wr(16'h18,48); wr(16'h1c,48);
  wr(16'h20,64); wr(16'h24,256); wr(16'h48,128);
  wr(16'h70,(48<<16)|48); wr(16'h74,32'd32768); wr(16'h78,32'd32768);
  wr(16'h7c,32'd65536); wr(16'h80,0); wr(16'h84,0); wr(16'h88,32'd65536);
  wr(16'h8c,32'hffffffff); wr(16'h90,0);
  start;
  for(y=0;y<48;y=y+1) for(x=0;x<48;x=x+1) begin
   fgp=sprpx(x%16,y%16);
   exp=gold(fgp,bgpx(x%16,y%16));
   got=mem[idx(BG+(120+y)*256+(100+x)*4)];
   if(got!==exp) begin
    $display("AFFINE-big bad %0d,%0d got %h exp %h fg %h",x,y,got,exp,fgp);
    errors=errors+1; if(errors>8) begin $display("too many"); $finish; end
   end
  end
 end
 $display("== affine-big : errors=%0d",errors);
 if(errors==0) $display("PASS: fill/copy/blend/colorkey all match golden model");
 else          $display("FAIL: %0d mismatches",errors);
 $finish;
end

initial begin #20000000; $display("FAIL: global timeout"); $finish; end

blit_dma_w2 u(
 .clk(clk),.reset(reset),.ddr_ready(1'b1),
 .paddr(paddr),.psel(psel),.penable(penable),.pwrite(pwrite),.pwdata(pwdata),
 .prdata(prdata),.pready(pready),.pslverror(pslverr),.irq(irq),
 .m_awaddr(awaddr),.m_awlen(awlen),.m_awvalid(awvalid),.m_awready(awready),
 .m_wdata(wdata),.m_wstrb(wstrb),.m_wlast(wlast),.m_wvalid(wvalid),.m_wready(wready),
 .m_bresp(bresp),.m_bvalid(bvalid),.m_bready(bready),
 .m_araddr(araddr),.m_arlen(arlen),.m_arvalid(arvalid),.m_arready(arready),
 .m_rdata(rdata),.m_rresp(rresp),.m_rlast(rlast),.m_rvalid(rvalid),.m_rready(rready));
endmodule
