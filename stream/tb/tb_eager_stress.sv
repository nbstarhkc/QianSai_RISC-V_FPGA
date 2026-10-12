// tb_eager_stress.sv — bg eager 洪泛竞态长程随机复现。
// 板上症状（flag14=1）：FAIL=0x204 = bg_err（error_code=4，RLAST 计数错/总线错）。
// 旧 tb_eager_hang 的 slave arready 恒 1 —— 板上真实链路有 AR 背压（NCTX=6 满时
// m_arready=0 把 bg 槽游标钉住数拍），竞态要背压+变对齐才显形。
// 本 tb：AR/R/AW 随机背压 + 变宽(1..44)变对齐 + 透明/混合/copy 行随机纹理 +
// flag14 随机 + op1/2/4 混打。判据：限时 done、error_code=0、affine 像素金标准。
`timescale 1ns/1ps
module tb_eager_stress;
integer errors=0, seed=1, cmds=0, hangs=0, bgerrs=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;

localparam NW=32'hC00000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction

reg [15:0] paddr=0; reg psel=0, penable=0, pwrite=0; reg [31:0] pwdata=0;
wire [31:0] prdata; wire pready, pslverr, irq;
wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready=0;
wire [63:0] wdata; wire [7:0] wstrb; wire wlast, wvalid; reg wready=0;
reg [1:0] bresp=0; reg bvalid=0; wire bready;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready=0;
reg [63:0] rdata=0; reg [1:0] rresp=0; reg rlast=0, rvalid=0; wire rready;
wire m_fill; wire [31:0] m_fill_color; wire [13:0] perf_events;

reg [31:0] waddr_r; reg [8:0] wpx_left; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg rstate=0;
reg [31:0] pend_addr[0:31]; reg [7:0] pend_len[0:31];
integer pend_n=0, pend_p=0;

task automatic put_px(input [31:0] a, input [31:0] p, input [3:0] be);
begin
 if(be[0]) mem[idx(a)][7:0]=p[7:0]; if(be[1]) mem[idx(a)][15:8]=p[15:8];
 if(be[2]) mem[idx(a)][23:16]=p[23:16]; if(be[3]) mem[idx(a)][31:24]=p[31:24];
end
endtask

// 随机背压 slave：AR 排队（板上桥的 NCTX 行为）+ R 随机间隙 + 2px/拍读
wire rd_pair = (raddr_r[3:2]!=2'd3) && (rcnt+8'd1 <= rlen_r);
always @(posedge clk) begin
 if(reset) begin
  wactive<=0; bvalid<=0; rstate<=0; rvalid<=0;
  awready<=1; wready<=1; arready<=1; pend_n=0; pend_p=0;
 end else begin
  awready <= (($random(seed)%100+100)%100)<85;
  wready  <= (($random(seed)%100+100)%100)<85;
  arready <= (($random(seed)%100+100)%100)<65;
  if(bvalid && bready) bvalid<=0;
  if(awvalid && awready) begin
   if(m_fill) begin
    /* FAST_FILL 快路：桥按 m_fill_color 代写，引擎不出 W 拍，直接回 B */
    for(x=0;x<({1'b0,awlen}+9'd1)*2;x=x+1) put_px(awaddr+x*4, m_fill_color, 4'hf);
    bvalid<=1;
   end else begin waddr_r<=awaddr; wpx_left<={1'b0,awlen}+9'd1; wactive<=1; end
  end
  if(wactive && wvalid && wready) begin
   if(wstrb[7:4]!=4'b0 && wpx_left>1) begin
    put_px(waddr_r, wdata[31:0], wstrb[3:0]);
    put_px(waddr_r+4, wdata[63:32], (wstrb[7:4]==4'h8)?4'h0:wstrb[7:4]);
    waddr_r<=waddr_r+8; wpx_left<=wpx_left-2;
   end else begin put_px(waddr_r, wdata[31:0], wstrb[3:0]); waddr_r<=waddr_r+4; wpx_left<=wpx_left-1; end
   if(wlast) begin wactive<=0; bvalid<=1; end
  end
  if(arvalid && arready) begin
   pend_addr[pend_n]=araddr; pend_len[pend_n]=arlen; pend_n=(pend_n+1)&31;
  end
  if(rstate==0) begin
   if(pend_p!=pend_n) begin
    raddr_r<=pend_addr[pend_p]; rlen_r<=pend_len[pend_p]; rcnt<=0; rstate<=1;
    pend_p=(pend_p+1)&31;
   end
  end else if(!rvalid) begin
   if((($random(seed)%100+100)%100)<80) begin
    rvalid<=1;
    rdata<={mem[idx(raddr_r)+(rd_pair?1:0)],mem[idx(raddr_r)]};
    rresp<=0; rlast<=((rcnt+(rd_pair?1:0))==rlen_r);
   end
  end else if(rready) begin
   rvalid<=0;
   raddr_r<=raddr_r+(rd_pair?8:4);
   if(rcnt+(rd_pair?1:0)>=rlen_r) rstate<=0; else rcnt<=rcnt+(rd_pair?2:1);
  end
 end
end

// 不变量监控：eager 下块不得在 bg 读在途/请求未消费时被重新分配
integer viol=0;
always @(posedge clk) if(!reset && dut.state==4 && dut.r_state==0 && dut.cfg_flags[14]
    && !dut.b_valid[dut.r_buf] && !dut.b_busy[dut.r_buf] && !dut.b_pending[dut.r_buf]
    && (dut.b_bg_inflight[dut.r_buf] || dut.b_bg_request[dut.r_buf])) begin
 viol=viol+1;
 if(viol<6) $display("VIOL t=%0t blk=%0d inflight=%b request=%b skip=%b done=%b slotmap=%b%b%b%b",
   $time,dut.r_buf,dut.b_bg_inflight[dut.r_buf],dut.b_bg_request[dut.r_buf],
   dut.b_skip[dut.r_buf],dut.b_bg_done[dut.r_buf],
   dut.bg_sbuf[3],dut.bg_sbuf[2],dut.bg_sbuf[1],dut.bg_sbuf[0]);
end

blit_dma_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) dut(
 .clk(clk), .reset(reset), .ddr_ready(1'b1),
 .paddr(paddr), .psel(psel), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata), .pready(pready), .pslverror(pslverr), .irq(irq),
 .m_awaddr(awaddr), .m_awlen(awlen), .m_awvalid(awvalid), .m_awready(awready),
 .m_wdata(wdata), .m_wstrb(wstrb), .m_wlast(wlast), .m_wvalid(wvalid), .m_wready(wready),
 .m_bresp(bresp), .m_bvalid(bvalid), .m_bready(bready),
 .m_araddr(araddr), .m_arlen(arlen), .m_arvalid(arvalid), .m_arready(arready),
 .m_rdata(rdata), .m_rresp(rresp), .m_rlast(rlast), .m_rvalid(rvalid), .m_rready(rready),
 .m_fill(m_fill), .m_fill_color(m_fill_color), .perf_events(perf_events)
);

task wr(input [15:0] a, input [31:0] d);
begin @(negedge clk); paddr=a; pwdata=d; pwrite=1; psel=1; penable=0;
 @(negedge clk); penable=1; wait(pready===1'b1); @(negedge clk); psel=0; penable=0; pwrite=0; end
endtask
task rd(input [15:0] a, output [31:0] d);
begin @(negedge clk); paddr=a; pwrite=0; psel=1; penable=0;
 @(negedge clk); penable=1; wait(pready===1'b1); d=prdata;
 @(negedge clk); psel=0; penable=0; pwrite=0; end
endtask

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

integer op, w, h, sx, sy, dx, dy, x, y, guard, f14, docheck, i;
reg [31:0] st, code, got, exp, fgp, bgp;
localparam BASE=32'h00200000, TEX=32'h00800000, SRC2=32'h00600000;
initial begin
 if(!$value$plusargs("seed=%d", seed)) seed=1;
 // 纹理 64x64：随机行型（全透/全不透/半透混），像素值可从 mem 直读做金标准
 for(y=0;y<64;y=y+1) for(x=0;x<64;x=x+1) begin
  case((($random(seed)%4)+4)%4)
   0: mem[idx(TEX+(y*64+x)*4)] = {8'hff, 24'(((y*64+x)*32'h010101) ^ 32'h00334455)};
   1: mem[idx(TEX+(y*64+x)*4)] = {8'h80, 24'(((y*64+x)*32'h010101) ^ 32'h00112233)};
   2: mem[idx(TEX+(y*64+x)*4)] = {8'h3f, 24'(((y*64+x)*32'h010101) ^ 32'h00445566)};
   default: mem[idx(TEX+(y*64+x)*4)] = {8'hff, 24'(((y*64+x)*32'h010101) ^ 32'h00778899)};
  endcase
 end
 // 帧区 bg：确定性公式（金标准可重算）；帧间 0x2000
 for(i=0;i<420;i=i+1)
  for(y=0;y<32;y=y+1) for(x=0;x<56;x=x+1)
   mem[idx(BASE+i*32'h2000+y*256+x*4)] = 32'h7f000000 ^ ((i*7+y*3+x)*32'h010101);
 for(y=0;y<64;y=y+1) for(x=0;x<64;x=x+1)
  mem[idx(SRC2+(y*64+x)*4)] = mem[idx(TEX+(y*64+x)*4)];
 repeat(20) @(posedge clk); reset=0; repeat(5) @(posedge clk);

 for(cmds=0;cmds<400;cmds=cmds+1) begin
  op = (((($random(seed)%10)+10)%10)==0) ? (((($random(seed)%2)+2)%2)?32'd1:32'd2) : 32'd4;
  w  = 1+(((($random(seed)%44)+44)%44));
  h  = 1+(((($random(seed)%24)+24)%24));
  sx = ((($random(seed)%(65-w))+(65-w))%(65-w)); sy = ((($random(seed)%(65-h))+(65-h))%(65-h));
  dx = ((($random(seed)%(57-w))+(57-w))%(57-w)); dy = ((($random(seed)%(33-h))+(33-h))%(33-h));
  f14 = 1;
  docheck = (op==4);                 /* 只对 affine+add=0 做像素金标准 */
  wr(16'h44, f14?32'd30720:32'd14336);
  wr(16'h0c,op);
  wr(16'h10,(op==32'd2)?(SRC2+((sy*64+sx)*4)):(TEX+((sy*64+sx)*4)));
  wr(16'h14,BASE+cmds*32'h2000+dy*256+dx*4);
  wr(16'h18,w); wr(16'h1c,h);
  wr(16'h20,256); wr(16'h24,256); wr(16'h48,128);
  wr(16'h70,(64<<16)|64); wr(16'h74,32'd32768); wr(16'h78,32'd32768);
  wr(16'h7c,32'd65536); wr(16'h80,0); wr(16'h84,0); wr(16'h88,32'd65536);
  wr(16'h8c,32'hffffffff); wr(16'h90,0);
  wr(16'h08,1);
  guard=0; st=0;
  while(!st[1] && guard<30000) begin rd(16'h04,st); guard=guard+1; end
  if(!st[1]) begin
   hangs=hangs+1; errors=errors+1;
   $display("HANG cmd=%0d op=%0d %0dx%0d d=(%0d,%0d) f14=%0d st=%08x r_state=%0d w_state=%0d",
     cmds,op,w,h,dx,dy,f14,st,dut.r_state,dut.w_state);
   if(hangs>2) begin $display("TB_EAGER_STRESS FAIL (wedged) seed=%0d",seed); $finish; end
  end
  if(st[2]) begin
   rd(16'h34,code); errors=errors+1; bgerrs=bgerrs+1;
   $display("BGERR cmd=%0d op=%0d %0dx%0d d=(%0d,%0d) f14=%0d code=%08x",
     cmds,op,w,h,dx,dy,f14,code);
   if(bgerrs>6) begin $display("TB_EAGER_STRESS FAIL bgerrs=%0d seed=%0d",bgerrs,seed); $finish; end
  end
  if(docheck) begin
   for(y=0;y<h;y=y+2) for(x=0;x<w;x=x+2) begin
    fgp=mem[idx(TEX+((sy+y)*64+(sx+x))*4)];
    bgp=32'h7f000000 ^ ((cmds*7+(dy+y)*3+(dx+x))*32'h010101);
    exp=gold(fgp,bgp);
    got=mem[idx(BASE+cmds*32'h2000+(dy+y)*256+(dx+x)*4)];
    if(got!==exp) begin
     errors=errors+1;
     if(errors<4) begin
      $display("PX cmd=%0d %0d,%0d got %h exp %h fg %h f14=%0d", cmds,x,y,got,exp,fgp,f14);
      for(i=-6;i<=6;i=i+1) begin
       if(x+i>=0 && x+i<w) begin
        fgp=mem[idx(TEX+((sy+y)*64+(sx+x+i))*4)];
        bgp=32'h7f000000 ^ ((cmds*7+(dy+y)*3+(dx+x+i))*32'h010101);
        exp=gold(fgp,bgp);
        $display("   x%+0d exp=%h got=%h %s",i,exp,
          mem[idx(BASE+cmds*32'h2000+(dy+y)*256+(dx+x+i)*4)],
          (mem[idx(BASE+cmds*32'h2000+(dy+y)*256+(dx+x+i)*4)]===exp)?"ok":"BAD");
       end
      end
      i=-4;
      while(i<=4) begin
       if(y+i>=0 && y+i<h) begin
        fgp=mem[idx(TEX+((sy+y+i)*64+(sx+x))*4)];
        bgp=32'h7f000000 ^ ((cmds*7+(dy+y+i)*3+(dx+x))*32'h010101);
        exp=gold(fgp,bgp);
        $display("   y%+0d exp=%h got=%h %s",i,exp,
          mem[idx(BASE+cmds*32'h2000+(dy+y+i)*256+(dx+x)*4)],
          (mem[idx(BASE+cmds*32'h2000+(dy+y+i)*256+(dx+x)*4)]===exp)?"ok":"BAD");
       end
       i=i+1;
      end
     end
    end
   end
  end
 end
 if(errors==0) $display("TB_EAGER_STRESS PASS (400 cmds, seed=%0d)",seed);
 else $display("TB_EAGER_STRESS FAIL errors=%0d hangs=%0d bgerrs=%0d seed=%0d",errors,hangs,bgerrs,seed);
 $finish;
end
initial begin #400000000; $display("TB_EAGER_STRESS TIMEOUT errors=%0d",errors); $finish; end
endmodule
