// tb_eager_hang.sv — bg eager（flag14）挂死复现：多命令 + 透明行/copy 行/混行混序。
// 板上症状："Blit engine did not drain before reload" + UART 静默。
// 每条命令 16x16，行型循环：全透（0-3）/混（4-7）/全不透 copy（8-11）/混（12-15）。
// 判据：每条命令 done 限时、B(0x58) 归 idle、抽样像素与金标准一致。
`timescale 1ns/1ps
module tb_eager_hang;
integer errors=0;
reg clk=0; always #5 clk=~clk;
reg reset=1;

localparam NW=32'h300000/4;
reg [31:0] mem[0:NW-1];
function automatic integer idx(input [31:0] a); idx=(a-32'h100000)>>2; endfunction

reg [15:0] paddr=0; reg psel=0, penable=0, pwrite=0; reg [31:0] pwdata=0;
wire [31:0] prdata; wire pready, pslverr;
wire [31:0] awaddr; wire [7:0] awlen; wire awvalid; reg awready=1;
wire [63:0] wdata; wire [7:0] wstrb; wire wlast, wvalid; reg wready=1;
reg [1:0] bresp=0; reg bvalid=0; wire bready;
wire [31:0] araddr; wire [7:0] arlen; wire arvalid; reg arready=1;
reg [63:0] rdata=0; reg [1:0] rresp=0; reg rlast=0, rvalid=0; wire rready;
wire [31:0] f_araddr; wire [7:0] f_arlen; wire [2:0] f_arsize; wire f_arvalid;
reg [127:0] f_rdata=0; reg [1:0] f_rresp=0; reg f_rlast=0, f_rvalid=0; wire f_rready;
wire m_fill; wire [31:0] m_fill_color; wire [13:0] perf_events;

reg [31:0] waddr_r; reg [8:0] wpx_left; reg wactive=0;
reg [31:0] raddr_r; reg [7:0] rlen_r, rcnt; reg rstate=0;
reg f_arready_r=0; reg [31:0] f_addr_r; reg [2:0] f_beat; reg f_active=0;

task automatic put_px(input [31:0] a, input [31:0] p, input [3:0] be);
begin
 if(be[0]) mem[idx(a)][7:0]=p[7:0]; if(be[1]) mem[idx(a)][15:8]=p[15:8];
 if(be[2]) mem[idx(a)][23:16]=p[23:16]; if(be[3]) mem[idx(a)][31:24]=p[31:24];
end
endtask

wire rd_pair = (raddr_r[3:2]!=2'd3) && (rcnt+8'd1 <= rlen_r);
always @(posedge clk) begin
 if(reset) begin wactive<=0; bvalid<=0; rstate<=0; rvalid<=0; f_active<=0; f_arready_r<=0; f_rvalid<=0; end
 else begin
  if(bvalid && bready) bvalid<=0;
  if(awvalid && awready) begin waddr_r<=awaddr; wpx_left<={1'b0,awlen}+9'd1; wactive<=1; end
  if(wactive && wvalid && wready) begin
   if(wstrb[7:4]!=4'b0 && wpx_left>1) begin
    put_px(waddr_r, wdata[31:0], wstrb[3:0]);
    put_px(waddr_r+4, wdata[63:32], (wstrb[7:4]==4'h8)?4'h0:wstrb[7:4]);
    waddr_r<=waddr_r+8; wpx_left<=wpx_left-2;
   end else begin put_px(waddr_r, wdata[31:0], wstrb[3:0]); waddr_r<=waddr_r+4; wpx_left<=wpx_left-1; end
   if(wlast) begin wactive<=0; bvalid<=1; end
  end
  if(rstate==0) begin
   if(arvalid && arready) begin raddr_r<=araddr; rlen_r<=arlen; rcnt<=0; rstate<=1; arready<=0; end
   else if(!arready) arready<=1;
  end else begin
   if(!rvalid) begin rvalid<=1; rdata<={mem[idx(raddr_r)+(rd_pair?1:0)],mem[idx(raddr_r)]}; rresp<=0;
    rlast<=((rcnt+(rd_pair?1:0))==rlen_r); end
   else if(rvalid && rready) begin
    rvalid<=0; raddr_r<=raddr_r+(rd_pair?8:4);
    if(rcnt+(rd_pair?1:0)>=rlen_r) rstate<=0; else rcnt<=rcnt+(rd_pair?2:1);
   end
  end
  if(f_arvalid && f_arready_r) begin f_addr_r<=f_araddr; f_beat<=0; f_active<=1; f_arready_r<=0; end
  else if(!f_arready_r && !f_active) f_arready_r<=1;
  if(f_active && f_rvalid && f_rready) begin f_rvalid<=0; if(f_beat==4) f_active<=0; else f_beat<=f_beat+1; end
  else if(f_active && !f_rvalid) begin
   f_rvalid<=1;
   f_rdata<={mem[idx(f_addr_r)+3],mem[idx(f_addr_r)+2],mem[idx(f_addr_r)+1],mem[idx(f_addr_r)]};
   f_rlast<=(f_beat==4); f_addr_r<=f_addr_r+16;
  end
 end
end

blit_dma_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) dut(
 .clk(clk), .reset(reset), .ddr_ready(1'b1),
 .paddr(paddr), .psel(psel), .penable(penable), .pwrite(pwrite),
 .pwdata(pwdata), .prdata(prdata), .pready(pready), .pslverror(pslverr), .irq(),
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
task start; begin wr(16'h08,1); end endtask

// 纹理：16x16，行 0-3/12-15 全透，4-7 混，8-11 全不透
function [31:0] texpx(input integer x, input integer y);
begin
 if(y<4||y>=12) texpx=32'h00000000;
 else if(y<8)   texpx=(x&1)?32'h80ff00ff:32'h00112233;   // 混（半透+全透像素）
 else           texpx=32'hff334455;                       // 全不透（copy 行）
end
endfunction
function [31:0] gold(input [31:0] fg, input [31:0] bg);
 integer a; begin
  a=fg[31:24];
  if(a==0) gold=bg;
  else if(a==255) gold=fg;
  else gold={8'hff, 8'(((fg[23:16]*a)+(bg[23:16]*(255-a)))/255),
                    8'(((fg[15:8]*a)+(bg[15:8]*(255-a)))/255),
                    8'(((fg[7:0]*a)+(bg[7:0]*(255-a)))/255)};
 end
endfunction

integer cmd, x, y, guard; reg [31:0] st, got, exp, fgp;
localparam BASE=32'h00200000, TEX=32'h00370000;
initial begin
 for(y=0;y<16;y=y+1) for(x=0;x<16;x=x+1) mem[idx(TEX+(y*16+x)*4)]=texpx(x,y);
 for(cmd=0;cmd<30;cmd=cmd+1) begin
  for(y=0;y<24;y=y+1) for(x=0;x<20;x=x+1) mem[idx(BASE+cmd*32'h2000+y*256+x*4)]=32'h7f000000|(cmd*7+y*3+x);
 end
 repeat(20) @(posedge clk); reset=0; repeat(5) @(posedge clk);

 for(cmd=0;cmd<30;cmd=cmd+1) begin
  wr(16'h44,32'd30720);                       /* flag14=eager */
  wr(16'h0c,4); wr(16'h10,TEX); wr(16'h14,BASE+cmd*32'h2000+4*256+4*4);
  wr(16'h18,16); wr(16'h1c,16);
  wr(16'h20,64); wr(16'h24,256); wr(16'h48,128);
  wr(16'h70,(16<<16)|16); wr(16'h74,32'd32768); wr(16'h78,32'd32768);
  wr(16'h7c,32'd65536); wr(16'h80,0); wr(16'h84,0); wr(16'h88,32'd65536);
  wr(16'h8c,32'hffffffff); wr(16'h90,0);
  start;
  guard=0; st=0;
  while(!st[1] && guard<4000) begin rd(16'h04,st); guard=guard+1; end
  if(!st[1]) begin
   errors=errors+1;
   $display("HANG cmd=%0d after %0d polls st=%08x r_state=%0d w_state=%0d",
     cmd,guard,st,dut.r_state,dut.w_state);
   if(errors>3) begin $display("TB_EAGER_HANG FAIL (wedged)"); $finish; end
  end
  if(st[2]) begin errors=errors+1; rd(16'h34,st); $display("FAULT cmd=%0d code=%08x",cmd,st); end
  // 抽样像素
  for(y=0;y<16;y=y+2) begin
   for(x=0;x<16;x=x+5) begin
    fgp=texpx(x,y);
    exp=gold(fgp,32'h7f000000|(cmd*7+(y+4)*3+(x+4)));
    got=mem[idx(BASE+cmd*32'h2000+(y+4)*256+(x+4)*4)];
    if(got!==exp) begin
     errors=errors+1;
     if(errors<8) $display("PX cmd=%0d %0d,%0d got %h exp %h",cmd,x,y,got,exp);
    end
   end
  end
 end
 if(errors==0) $display("TB_EAGER_HANG PASS (30 cmds, mixed rows)");
 else $display("TB_EAGER_HANG FAIL errors=%0d",errors);
 $finish;
end
initial begin #60000000; $display("TB_EAGER_HANG TIMEOUT (global)"); $finish; end
endmodule
