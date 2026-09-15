// Three fixed 64x32 keyed grid planes, evaluated in parallel and resolved in
// original command order. No filtering, destination reads or texture uploads.
// Params: 3 * {m00,m01,m10,m11,u0,v0,line_color,enabled}, all little endian.
// u0/v0 refer to the field's left edge on row zero. Coordinates wrap at 32 bits.
module bg3_engine(
 input wire clk,reset,start,
 input wire [31:0] param_addr,dst,width,height,stride,clear_color,field_x,field_w,
 input wire [31:0] u_half,v_half,
 input wire field_only,
 input wire [7:0] bleed,
 input wire [7:0] cap,
 output wire busy, output reg done, output reg [31:0] error_code,
 output wire [31:0] araddr, output wire [7:0] arlen, output wire arvalid,
 input wire arready,input wire [31:0] rdata,input wire [1:0] rresp,
 input wire rlast,rvalid,output wire rready,
 output wire [31:0] awaddr,output wire [7:0] awlen,output wire awvalid,input wire awready,
 output reg [31:0] wdata,output reg wlast,wvalid,input wire wready,
 input wire [1:0] bresp,input wire bvalid,output wire bready
);
localparam IDLE=0,PAR=1,PR=2,INIT=3,SETUP=4,AW=5,WD=6,WB=7,ADV=8,FIN=9;
reg [3:0] state;
reg [31:0] params[0:23];
reg [4:0] pi;
reg [5:0] pbeats,pleft;
reg p_error;
reg [31:0] x,y,rowbase,chunk_addr;
reg [31:0] u[0:2],v[0:2],row_u[0:2],row_v[0:2];
reg [7:0] beats,issued;
wire [31:0] pa=param_addr+{25'b0,pi,2'b0};
wire [10:0] page_left=(13'd4096-{1'b0,pa[11:0]})>>2;
wire [5:0] param_beats=page_left < (24-pi) ? page_left[5:0] : 24-pi;
wire [31:0] next_addr=rowbase+x*4;
wire [12:0] page_cap=(13'd4096-{1'b0,next_addr[11:0]})>>2;
wire [31:0] remain=row_end-x;
wire [7:0] chunk_cap=remain<cap ? remain[7:0] : cap;
wire [7:0] chunk=page_cap<chunk_cap ? page_cap[7:0] : chunk_cap;
reg [31:0] pixel;
integer k,j;
// field_only：只写 [field_x-bleed, field_x+field_w+bleed)，外侧保持上一帧内容
// （游戏内两侧只有静态底色，省掉整屏纯写）。bleed 是给 HUD/精灵溢出留的边带。
// u0/v0 原本就定义为场地左边界处的 u/v，而边带里 u/v 不推进（原设计如此），
// 所以边带写的是纯底色、进入场地时 u 正好对 —— 网格不会错位。
wire [31:0] row_begin = field_only ? (field_x-bleed) : 32'd0;
wire [31:0] row_end   = field_only ? (field_x+field_w+bleed) : width;
// 线判定：像素中心到网格线的距离 < 半个像素（阈值 = |grad u|/2 与 |grad v|/2，
// 单位是 texel，Q16.16，由软件算好放进描述符 word10/13）。
// 为什么不是原来的 u[21:16]==0：那只有采样点恰好落在 texel 边界 1/64 texel 内才画线，
// 而 1 texel ≈ 1.086 像素 —— 滚动时同一条线时而盖住 1 个像素、时而盖住 2 个，
// 宽度/亮度来回跳，肉眼就是细线抖动（原版是 GL 几何线，永远恰好 1 像素，所以不抖）。
// 改成“最近的像素”后每条线恒为 1 像素宽、按整像素步进，与原版观感一致。
// u 的周期是 64 texel（=2^22 个 Q16.16 单位），v 是 32 texel（=2^21）。
always @* begin
 pixel=clear_color;
 if(x>=field_x && x-field_x<field_w) begin
  for(j=0;j<3;j=j+1)
   if(params[j*8+7][0] && params[j*8+6]!=clear_color &&
      ((u[j][21:0] < u_half[21:0]) || (u[j][21:0] >= (22'h400000 - u_half[21:0])) ||
       (v[j][20:0] < v_half[20:0]) || (v[j][20:0] >= (21'h200000 - v_half[20:0]))))
    pixel=params[j*8+6];
 end
end
assign busy=state!=IDLE;
assign araddr=pa;
assign arlen=param_beats-1'b1;
assign arvalid=state==PAR;
assign rready=state==PR;
assign awaddr=chunk_addr;
assign awlen=beats-1'b1;
assign awvalid=state==AW;
assign bready=state==WB;
always @(posedge clk) begin
 if(reset) begin
  state<=IDLE;done<=0;error_code<=0;pi<=0;pbeats<=0;pleft<=0;p_error<=0;
  x<=0;y<=0;rowbase<=0;chunk_addr<=0;beats<=0;issued<=0;wvalid<=0;wdata<=0;wlast<=0;
  for(k=0;k<3;k=k+1) begin u[k]<=0;v[k]<=0;row_u[k]<=0;row_v[k]<=0;end
 end else begin
  done<=0;
  case(state)
   IDLE: if(start) begin pi<=0;p_error<=0;error_code<=0;state<=PAR;end
   PAR: if(arready) begin pbeats<=param_beats;pleft<=param_beats;state<=PR;end
   PR: if(rvalid) begin
    params[pi]<=rdata;pi<=pi+1'b1;pleft<=pleft-1'b1;
    if(rresp!=0 || (rlast!=(pleft==1))) p_error<=1;
    if(rlast) begin
     if(p_error || rresp!=0 || pleft!=1) begin error_code<=4;state<=FIN;end
     else state<=pi==23 ? INIT : PAR;
    end
   end
   INIT: begin
    x<=row_begin;y<=0;rowbase<=dst;
    for(k=0;k<3;k=k+1) begin
     u[k]<=params[k*8+4];v[k]<=params[k*8+5];
     row_u[k]<=params[k*8+4];row_v[k]<=params[k*8+5];
    end
    state<=SETUP;
   end
   SETUP: begin chunk_addr<=next_addr;beats<=chunk;issued<=0;state<=AW;end
   AW: if(awready) state<=WD;
   WD: begin
    if(!wvalid || wready) begin
     if(issued<beats) begin
      wdata<=pixel;wvalid<=1;wlast<=issued==beats-1'b1;issued<=issued+1'b1;
      if(x>=field_x && x-field_x<field_w)
       for(k=0;k<3;k=k+1) begin u[k]<=u[k]+params[k*8];v[k]<=v[k]+params[k*8+2];end
      x<=x+1;
     end else wvalid<=0;
    end
    if(wvalid && wready && wlast) begin wvalid<=0;state<=WB;end
   end
   WB: if(bvalid) begin
    if(bresp!=0) begin error_code<=3;state<=FIN;end
    else state<=ADV;
   end
   ADV: begin
    if(x==row_end) begin
     if(y+1==height) state<=FIN;
     else begin
      x<=0;y<=y+1;rowbase<=rowbase+stride;
      for(k=0;k<3;k=k+1) begin
       row_u[k]<=row_u[k]+params[k*8+1];row_v[k]<=row_v[k]+params[k*8+3];
       u[k]<=row_u[k]+params[k*8+1];v[k]<=row_v[k]+params[k*8+3];
      end
      state<=SETUP;
     end
    end else state<=SETUP;
   end
   FIN: begin done<=1;state<=IDLE;end
   default: state<=IDLE;
  endcase
 end
end
endmodule
