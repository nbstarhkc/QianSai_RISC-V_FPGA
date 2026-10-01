`ifndef AXI_RENDER_TARGET_V
`define AXI_RENDER_TARGET_V
`timescale 1ns/1ps
`include "rtl/efx_bram_sdp.v"
module axi_render_target #(parameter FAST_FILL=0,parameter TILE_BUFFER=1)(
 input wire clk, reset,
 input wire e_fill,
 input wire [31:0] e_fill_color,
 // engine side: 4-byte narrow beats
 input  wire [31:0] e_awaddr,
 input  wire [7:0]  e_awlen,
 input  wire        e_awvalid,
 output wire        e_awready,
 input  wire [31:0] e_wdata,
 input  wire [3:0]  e_wstrb,
 input  wire        e_wlast,
 input  wire        e_wvalid,
 output wire        e_wready,
 output wire [1:0]  e_bresp,
 output wire        e_bvalid,
 input  wire        e_bready,
 input  wire [31:0] e_araddr,
 input  wire [7:0]  e_arlen,
 input  wire        e_arvalid,
 output wire        e_arready,
 output wire [31:0] e_rdata,
 output wire [1:0]  e_rresp,
 output wire        e_rlast,
 output wire        e_rvalid,
 input  wire        e_rready,
 // SoC side: 16-byte full-width beats
 output wire [31:0]  s_awaddr,
 output wire [7:0]   s_awlen,
 output wire [2:0]   s_awsize,
 output wire         s_awvalid,
 input  wire         s_awready,
 output wire [127:0] s_wdata,
 output wire [15:0]  s_wstrb,
 output wire         s_wlast,
 output wire         s_wvalid,
 input  wire         s_wready,
 input  wire [1:0]   s_bresp,
 input  wire         s_bvalid,
 output wire         s_bready,
 output wire [31:0]  s_araddr,
 output wire [7:0]   s_arlen,
 output wire [2:0]   s_arsize,
 output wire         s_arvalid,
 input  wire         s_arready,
 input  wire [127:0] s_rdata,
 input  wire [1:0]   s_rresp,
 input  wire         s_rlast,
 input  wire         s_rvalid,
 output wire         s_rready
);
wire  d_fill;
wire [31:0] d_fill_color;
wire [31:0] d_awaddr;
wire [7:0] d_awlen;
wire  d_awvalid;
wire  d_awready;
wire [31:0] d_wdata;
wire [3:0] d_wstrb;
wire  d_wlast;
wire  d_wvalid;
wire  d_wready;
wire [1:0] d_bresp;
wire  d_bvalid;
wire  d_bready;
wire [31:0] d_araddr;
wire [7:0] d_arlen;
wire  d_arvalid;
wire  d_arready;
wire [31:0] d_rdata;
wire [1:0] d_rresp;
wire  d_rlast;
wire  d_rvalid;
wire  d_rready;
axi_bridge_128 #(.FAST_FILL(FAST_FILL)) ddr(
 .clk(clk),.reset(reset),
 .e_fill(d_fill),
 .e_fill_color(d_fill_color),
 .e_awaddr(d_awaddr),
 .e_awlen(d_awlen),
 .e_awvalid(d_awvalid),
 .e_awready(d_awready),
 .e_wdata(d_wdata),
 .e_wstrb(d_wstrb),
 .e_wlast(d_wlast),
 .e_wvalid(d_wvalid),
 .e_wready(d_wready),
 .e_bresp(d_bresp),
 .e_bvalid(d_bvalid),
 .e_bready(d_bready),
 .e_araddr(d_araddr),
 .e_arlen(d_arlen),
 .e_arvalid(d_arvalid),
 .e_arready(d_arready),
 .e_rdata(d_rdata),
 .e_rresp(d_rresp),
 .e_rlast(d_rlast),
 .e_rvalid(d_rvalid),
 .e_rready(d_rready),
 .s_awaddr(s_awaddr),
 .s_awlen(s_awlen),
 .s_awsize(s_awsize),
 .s_awvalid(s_awvalid),
 .s_awready(s_awready),
 .s_wdata(s_wdata),
 .s_wstrb(s_wstrb),
 .s_wlast(s_wlast),
 .s_wvalid(s_wvalid),
 .s_wready(s_wready),
 .s_bresp(s_bresp),
 .s_bvalid(s_bvalid),
 .s_bready(s_bready),
 .s_araddr(s_araddr),
 .s_arlen(s_arlen),
 .s_arsize(s_arsize),
 .s_arvalid(s_arvalid),
 .s_arready(s_arready),
 .s_rdata(s_rdata),
 .s_rresp(s_rresp),
 .s_rlast(s_rlast),
 .s_rvalid(s_rvalid),
 .s_rready(s_rready)
);
generate if(TILE_BUFFER)begin:tile
// 640 x 8 ARGB pixels, private to the ordered drawing engine. CPU and scanout
// never address this RAM. Bands are initialized before blending, then copied
// to normal DDR. Each local B follows the committed RAM write; DDR B is passed
// through unchanged. There is one read and one write transaction at a time.
localparam TILE_BASE=32'h00600000, TILE_END=32'h00605000;
// Explicit 1024-word banks prevent Efinity from rounding a 5120-word array up
// to 8192 words. Five banks use 20 RAM blocks instead of 32.
wire [31:0] bank_pixel[0:4];
wire ar_local=e_araddr[31:16]==TILE_BASE[31:16];
wire aw_local=e_awaddr[31:16]==TILE_BASE[31:16];
wire [32:0] ar_end={1'b0,e_araddr}+(({25'b0,e_arlen}+33'd1)<<2);
wire [32:0] aw_end={1'b0,e_awaddr}+(({25'b0,e_awlen}+33'd1)<<2);
reg r_busy,r_local,r_bad,r_valid,r_last;
reg [12:0] r_index;
reg [8:0] r_left;
reg [2:0] r_bank;
wire [31:0] r_pixel=bank_pixel[r_bank];
assign e_arready=!r_busy&&(ar_local||d_arready);
assign d_araddr=e_araddr;assign d_arlen=e_arlen;
assign d_arvalid=!r_busy&&!ar_local&&e_arvalid;
assign d_rready=r_busy&&!r_local&&e_rready;
assign e_rvalid=r_busy&&(r_local?r_valid:d_rvalid);
assign e_rdata=r_local?(r_bad?32'b0:r_pixel):d_rdata;
assign e_rresp=r_local?(r_bad?2'b11:2'b00):d_rresp;
assign e_rlast=r_local?r_last:d_rlast;
wire r_load=r_busy&&r_local&&r_left!=0&&(!r_valid||e_rready);
always @(posedge clk)if(r_load)r_bank<=r_index[12:10];
always @(posedge clk)begin
 if(reset)begin r_busy<=0;r_local<=0;r_bad<=0;r_valid<=0;r_last<=0;r_index<=0;r_left<=0;end
 else begin
  if(e_arvalid&&e_arready)begin
   r_busy<=1;r_local<=ar_local;r_bad<=e_araddr[1:0]!=0||ar_end>{1'b0,TILE_END};
   r_index<=e_araddr[14:2];r_left<={1'b0,e_arlen}+9'd1;r_valid<=0;
  end
  if(r_local&&e_rready)r_valid<=0;
  if(r_load)begin r_valid<=1;r_last<=r_left==1;r_left<=r_left-1'b1;r_index<=r_index+1'b1;end
  if(e_rvalid&&e_rready&&e_rlast)r_busy<=0;
 end
end

reg w_busy,w_local,w_fill,w_bad,w_valid;
reg [12:0] w_index;
reg [8:0] w_left;
reg [31:0] w_color;
reg [1:0] w_resp;
assign e_awready=!w_busy&&(aw_local||d_awready);
assign d_awaddr=e_awaddr;assign d_awlen=e_awlen;
assign d_awvalid=!w_busy&&!aw_local&&e_awvalid;
assign d_fill=e_fill;assign d_fill_color=e_fill_color;
assign d_wdata=e_wdata;assign d_wstrb=e_wstrb;assign d_wlast=e_wlast;
assign d_wvalid=w_busy&&!w_local&&e_wvalid;
assign e_wready=w_busy&&(w_local?(!w_fill&&!w_valid&&w_left!=0):d_wready);
assign d_bready=w_busy&&!w_local&&e_bready;
assign e_bvalid=w_busy&&(w_local?w_valid:d_bvalid);
assign e_bresp=w_local?w_resp:d_bresp;
wire w_store=w_busy&&w_local&&!w_valid&&w_left!=0&&(w_fill||(e_wvalid&&e_wready));
wire [31:0] store_data=w_fill?w_color:e_wdata;
wire [3:0] store_mask=w_fill?4'hf:e_wstrb;
genvar bank,lane;
for(bank=0;bank<5;bank=bank+1)begin:banks
 // Official efx_bram SDP per byte lane (4 x 1024x8) so store_mask maps 1:1.
 wire [31:0] lane_q;
 assign bank_pixel[bank]=lane_q;
 wire bank_re = r_load && !r_bad && (r_index[12:10]==bank);
 wire bank_we = w_store && !w_bad && (w_index[12:10]==bank);
 for(lane=0;lane<4;lane=lane+1)begin:bytes
  wire [7:0] lq;
  assign lane_q[lane*8+:8] = lq;
  efx_bram_sdp #(.WIDTH(8),.AW(10),.COLW(8)) u_px(
   .clk(clk),.rclk(clk),
   .we(bank_we),.we_byte(store_mask[lane]),
   .waddr(w_index[9:0]),.wdata(store_data[lane*8+:8]),
   .re(bank_re),.raddr(r_index[9:0]),.rdata(lq)
  );
 end
end
always @(posedge clk)begin
 if(reset)begin w_busy<=0;w_local<=0;w_fill<=0;w_bad<=0;w_valid<=0;w_index<=0;w_left<=0;w_color<=0;w_resp<=0;end
 else begin
  if(e_awvalid&&e_awready)begin
   w_busy<=1;w_local<=aw_local;w_fill<=FAST_FILL&&e_fill;w_color<=e_fill_color;
   w_bad<=e_awaddr[1:0]!=0||aw_end>{1'b0,TILE_END};
   w_resp<=(e_awaddr[1:0]!=0||aw_end>{1'b0,TILE_END})?2'b11:2'b00;
   w_index<=e_awaddr[14:2];w_left<={1'b0,e_awlen}+9'd1;w_valid<=0;
  end
  if(w_store)begin
   w_left<=w_left-1'b1;w_index<=w_index+1'b1;
   if(!w_fill&&(e_wlast!=(w_left==1)))w_resp<=2'b10;
   if(w_left==1)w_valid<=1;
  end
  if(e_bvalid&&e_bready)begin w_busy<=0;w_valid<=0;end
 end
end
end else begin:direct
 assign d_fill=e_fill;assign d_fill_color=e_fill_color;
 assign d_awaddr=e_awaddr;assign d_awlen=e_awlen;assign d_awvalid=e_awvalid;
 assign e_awready=d_awready;
 assign d_wdata=e_wdata;assign d_wstrb=e_wstrb;assign d_wlast=e_wlast;assign d_wvalid=e_wvalid;
 assign e_wready=d_wready;assign e_bresp=d_bresp;assign e_bvalid=d_bvalid;assign d_bready=e_bready;
 assign d_araddr=e_araddr;assign d_arlen=e_arlen;assign d_arvalid=e_arvalid;assign e_arready=d_arready;
 assign e_rdata=d_rdata;assign e_rresp=d_rresp;assign e_rlast=d_rlast;assign e_rvalid=d_rvalid;
 assign d_rready=e_rready;
end endgenerate
endmodule
`endif
