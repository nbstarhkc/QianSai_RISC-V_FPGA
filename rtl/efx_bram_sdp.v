`ifndef EFX_BRAM_SDP_V
`define EFX_BRAM_SDP_V
`timescale 1ns/1ps
// Efinix efx_bram simple dual-port RAM built from EFX_RAM10 columns.
// One write port + one synchronous registered read (address at T -> data at T+1
// when re=1; output holds while re=0, matching the inferred memories).
//
// COLW selects the column primitive width and therefore the block count:
//   8  -> ceil(WIDTH/8)  columns of 1024x8   (AW <= 10)
//   10 -> ceil(WIDTH/10) columns of 1024x10 (AW <= 10)  // wide deep arrays
//   16 -> ceil(WIDTH/16) columns of 512x16  (AW <= 9)   // 32-bit @512
//   20 -> ceil(WIDTH/20) columns of 512x20  (AW <= 9)   // wide shallow arrays
// Dual-clock: tie rclk to clk for same-clock use; pass a separate rclk for
// video scanout (write on core clk, read on pixel clk).
// we is the master write enable. we_byte[WIDTH/8-1:0] masks byte lanes when
// we=1 (pass all-ones for a full-word write). we=0 never writes.
module efx_bram_sdp #(
 parameter WIDTH=32,
 parameter AW=10,
 parameter COLW=8,
 // READ_FIRST for same-clock (matches the old inferred memories). Dual-clock
 // (async) ports only allow READ_UNKNOWN -- pass that from video_scanout.
 parameter WRITE_MODE="READ_FIRST"
)(
 input wire clk,
 input wire rclk,
 input wire we,
 input wire [WIDTH/8-1:0] we_byte,
 input wire [AW-1:0] waddr,
 input wire [WIDTH-1:0] wdata,
 input wire re,
 input wire [AW-1:0] raddr,
 output wire [WIDTH-1:0] rdata
);
localparam NCOL = (WIDTH+COLW-1)/COLW;
localparam CAW  = (COLW==16||COLW==20)?9:10;
// Zero-extend the caller's address to the primitive port width (never slice
// past the declared range -- that produced X on every read).
wire [CAW-1:0] waddr_x = waddr;
wire [CAW-1:0] raddr_x = raddr;
genvar g;
generate
if(COLW==8 || COLW==10) begin: g8
 for(g=0;g<NCOL;g=g+1) begin: col
  localparam integer LO = g*COLW;
  localparam integer HI = ((g+1)*COLW-1 < WIDTH-1) ? (g+1)*COLW-1 : WIDTH-1;
  localparam integer CW = HI-LO+1;
  wire col_we = we && (CW==8 ? we_byte[LO/8] : 1'b1);
  wire [COLW-1:0] wpad = wdata[HI:LO];
  wire [COLW-1:0] rpad;
  assign rdata[HI:LO] = rpad[CW-1:0];
  EFX_RAM10 #(
   .READ_WIDTH(COLW),.WRITE_WIDTH(COLW),
   .OUTPUT_REG(1'b0),.WRITE_MODE(WRITE_MODE),
   .RESET_RAM("NONE"),.RESET_OUTREG("NONE")
  ) u_col(
   .WCLK(clk),.WE({2{col_we}}),.WCLKE(1'b1),.WADDREN(1'b1),
   .WDATA(wpad),.WADDR(waddr_x),
   .RCLK(rclk),.RE(re),.RST(1'b0),.RADDREN(1'b1),
   .RDATA(rpad),.RADDR(raddr_x)
  );
 end
end else if(COLW==16) begin: g16
 for(g=0;g<NCOL;g=g+1) begin: col
  localparam integer LO = g*16;
  localparam integer HI = ((g+1)*16-1 < WIDTH-1) ? (g+1)*16-1 : WIDTH-1;
  localparam integer CW = HI-LO+1;
  wire [15:0] wpad = wdata[HI:LO];
  wire [15:0] rpad;
  assign rdata[HI:LO] = rpad[CW-1:0];
  wire [1:0] be = we ? ((CW>8) ? {we_byte[LO/8+1], we_byte[LO/8]} :
                              {2{we_byte[LO/8]}}) : 2'b00;
  EFX_RAM10 #(
   .READ_WIDTH(16),.WRITE_WIDTH(16),
   .OUTPUT_REG(1'b0),.WRITE_MODE(WRITE_MODE),
   .RESET_RAM("NONE"),.RESET_OUTREG("NONE")
  ) u_col(
   .WCLK(clk),.WE(be),.WCLKE(1'b1),.WADDREN(1'b1),
   .WDATA(wpad),.WADDR(waddr_x),
   .RCLK(rclk),.RE(re),.RST(1'b0),.RADDREN(1'b1),
   .RDATA(rpad),.RADDR(raddr_x)
  );
 end
end else begin: g20
 for(g=0;g<NCOL;g=g+1) begin: col
  localparam integer LO = g*20;
  localparam integer HI = ((g+1)*20-1 < WIDTH-1) ? (g+1)*20-1 : WIDTH-1;
  localparam integer CW = HI-LO+1;
  wire [19:0] wpad = wdata[HI:LO];
  wire [19:0] rpad;
  assign rdata[HI:LO] = rpad[CW-1:0];
  wire [1:0] be = we ? 2'b11 : 2'b00;
  EFX_RAM10 #(
   .READ_WIDTH(20),.WRITE_WIDTH(20),
   .OUTPUT_REG(1'b0),.WRITE_MODE(WRITE_MODE),
   .RESET_RAM("NONE"),.RESET_OUTREG("NONE")
  ) u_col(
   .WCLK(clk),.WE(be),.WCLKE(1'b1),.WADDREN(1'b1),
   .WDATA(wpad),.WADDR(waddr_x),
   .RCLK(rclk),.RE(re),.RST(1'b0),.RADDREN(1'b1),
   .RDATA(rpad),.RADDR(raddr_x)
  );
 end
end
endgenerate
endmodule
`endif
