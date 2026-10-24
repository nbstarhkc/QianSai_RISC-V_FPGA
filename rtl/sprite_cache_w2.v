`ifndef SPRITE_CACHE_V
`define SPRITE_CACHE_V
`include "efx_bram_tdp.v"
`timescale 1ns/1ps
// Immutable source texture cache for affine sprites. Eight fully associative
// <=1024-pixel entries plus one <=4096-pixel entry. A source is contiguous ARGB;
// CPU source writes require force_reload on its next command (or global reset).
// AXI is used only during preload. Sampling is synchronous and never issues
// random DDR reads. Out-of-texture samples are transparent.
//
// The pixel store is the official Efinix efx_bram true dual-port RAM (see
// rtl/efx_bram_tdp.v): port A is read/write, port B is read-only. blit_dma only
// fills in CACHE_START/CACHE_WAIT and only samples in R_SAMPLE, so one physical
// read/write port plus one read port are enough for two pixels per clock and the
// cache keeps its 48 M9K footprint (32 + 16 blocks).
module sprite_cache(
 input wire clk,reset,start,force_reload,
 input wire [31:0] source,
 input wire [6:0] width,height,
 output reg ready,error,
 output reg [31:0] hits,misses,
 output wire [31:0] araddr,output wire [7:0] arlen,
 output wire arvalid,input wire arready,
 input wire [63:0] rdata,input wire [1:0] rresp,
 input wire rlast,rvalid,output wire rready,
 input wire sample_valid,
 input wire signed [31:0] sample_u,sample_v,
 input wire sample_valid_b,
 input wire signed [31:0] sample_u_b,sample_v_b,
 output reg pixel_valid,output reg [31:0] pixel,
 output reg pixel_valid_b,output reg [31:0] pixel_b
);
localparam IDLE=0,FIND=1,ADDRESS=2,READ=3,NEXT=4;
reg [2:0] state;
reg [31:0] tag[0:7];reg [13:0] shape[0:7];reg [7:0] valid;
reg [31:0] big_tag;reg [13:0] big_shape;reg big_valid;
reg [2:0] victim,slot;
reg large_tile;
reg [31:0] base,cursor;
reg [6:0] tw,th;
reg [12:0] remaining,write_index;
reg [8:0] burst,index;
reg failed;
reg sample_pending,sample_inside,sample_large;
reg sample_pending_b,sample_inside_b,sample_large_b;
wire fill_rx=(state==READ)&&rvalid;
wire inside_now=!sample_u[31]&&!sample_v[31]&&
                sample_u[30:16]<tw && sample_v[30:16]<th;
wire inside_now_b=!sample_u_b[31]&&!sample_v_b[31]&&
                  sample_u_b[30:16]<tw && sample_v_b[30:16]<th;
wire [11:0] sample_index=sample_v[21:16]*tw+sample_u[21:16];
wire [11:0] sample_index_b=sample_v_b[21:16]*tw+sample_u_b[21:16];
// Port A carries the preload write in the cycles where sampling is idle.
wire small_we=fill_rx&&!large_tile;
wire large_we=fill_rx&&large_tile;
// 2px/拍填充：rdata={第 i+1 字, 第 i 字}；跨 128 位行（(cursor 字对位+字对位)&3==3）
// 或 burst 末字单发。第二字走 TDP 的 B 口（装载期与采样互斥）。
wire [1:0] fill_lane = cursor[3:2] + index[1:0];
wire fill_two = fill_rx && (fill_lane!=2'd3) && (index+9'd1 < {1'b0,burst});
wire [12:0] small_a_addr=small_we?{slot,write_index[9:0]}:{slot,sample_index[9:0]};
wire [11:0] large_a_addr=large_we?write_index[11:0]:sample_index;
wire [12:0] small_b_addr=fill_two?{slot,(write_index[9:0]+10'd1)}:{slot,sample_index_b[9:0]};
wire [11:0] large_b_addr=fill_two?(write_index[11:0]+12'd1):sample_index_b;
wire [31:0] small_pa,small_pb,large_pa,large_pb;
efx_bram_tdp_8192x32 u_small(
 .clk(clk),.we_a(small_we),.addr_a(small_a_addr),.wdata_a(rdata[31:0]),.rdata_a(small_pa),
 .we_b(fill_two&&!large_tile),.addr_b(small_b_addr),.wdata_b(rdata[63:32]),.rdata_b(small_pb));
efx_bram_tdp_4096x32 u_large(
 .clk(clk),.we_a(large_we),.addr_a(large_a_addr),.wdata_a(rdata[31:0]),.rdata_a(large_pa),
 .we_b(fill_two&&large_tile),.addr_b(large_b_addr),.wdata_b(rdata[63:32]),.rdata_b(large_pb));
always @(posedge clk) begin
 if(reset)begin
  sample_pending<=0;sample_inside<=0;sample_large<=0;pixel_valid<=0;pixel<=0;
  sample_pending_b<=0;sample_inside_b<=0;sample_large_b<=0;pixel_valid_b<=0;pixel_b<=0;
 end else begin
  sample_pending<=sample_valid;
  if(sample_valid)begin sample_inside<=inside_now;sample_large<=large_tile;end
  pixel_valid<=sample_pending;
  if(sample_pending)pixel<=sample_inside?(sample_large?large_pa:small_pa):32'b0;
  sample_pending_b<=sample_valid_b;
  if(sample_valid_b)begin sample_inside_b<=inside_now_b;sample_large_b<=large_tile;end
  pixel_valid_b<=sample_pending_b;
  if(sample_pending_b)pixel_b<=sample_inside_b?(sample_large_b?large_pb:small_pb):32'b0;
 end
end
reg found;reg [2:0] found_slot;integer i;
always @* begin
 found=0;found_slot=0;
 for(integer j=0;j<8;j=j+1)if(valid[j]&&tag[j]==base&&shape[j]=={th,tw})begin found=1;found_slot=j;end
end
reg [12:0] chunk;
always @* begin
 chunk=remaining>128?13'd128:remaining;
 if(chunk>((13'd4096-{1'b0,cursor[11:0]})>>2))chunk=(13'd4096-{1'b0,cursor[11:0]})>>2;
end
assign araddr=cursor;assign arlen=burst[7:0]-1'b1;
assign arvalid=state==ADDRESS;assign rready=state==READ;
always @(posedge clk)begin
 if(reset)begin
  state<=IDLE;ready<=0;error<=0;hits<=0;misses<=0;valid<=0;big_valid<=0;
  victim<=0;slot<=0;large_tile<=0;base<=0;cursor<=0;tw<=0;th<=0;
  remaining<=0;write_index<=0;burst<=0;index<=0;failed<=0;
  big_tag<=0;big_shape<=0;
  for(i=0;i<8;i=i+1)begin tag[i]<=0;shape[i]<=0;end
 end else begin
  case(state)
   IDLE:if(start)begin
    ready<=0;error<=0;failed<=0;base<=source;cursor<=source;tw<=width;th<=height;
    remaining<=width*height;write_index<=0;large_tile<=width*height>1024;
    if(force_reload)begin valid<=0;big_valid<=0;end
    state<=FIND;
   end
   FIND:begin
    if((large_tile&&big_valid&&big_tag==base&&big_shape=={th,tw})||(!large_tile&&found))begin
     if(!large_tile)slot<=found_slot;
     hits<=hits+1;ready<=1;state<=IDLE;
    end else begin
     misses<=misses+1;slot<=victim;
     if(large_tile)big_valid<=0;else begin valid[victim]<=0;victim<=victim+1'b1;end
     burst<=chunk[8:0];state<=ADDRESS;
    end
   end
   ADDRESS:if(arready)begin index<=0;state<=READ;end
   READ:if(rvalid)begin
    write_index<=write_index+(fill_two?12'd2:12'd1);
    if(rresp!=0||(rlast!=((index+(fill_two?9'd1:9'd0))==burst-1'b1)))failed<=1;
    if(rlast)begin
     if(failed||rresp!=0||index+(fill_two?9'd1:9'd0)!=burst-1'b1)begin error<=1;ready<=1;state<=IDLE;end
     else begin remaining<=remaining-burst;cursor<=cursor+{21'b0,burst,2'b0};state<=NEXT;end
    end else if(index<255)index<=index+(fill_two?9'd2:9'd1);
   end
   NEXT:if(remaining==0)begin
    if(large_tile)begin big_tag<=base;big_shape<={th,tw};big_valid<=1;end
    else begin tag[slot]<=base;shape[slot]<={th,tw};valid[slot]<=1;end
    ready<=1;state<=IDLE;
   end else begin burst<=chunk[8:0];state<=ADDRESS;end
   default:state<=IDLE;
  endcase
 end
end
endmodule

`endif
