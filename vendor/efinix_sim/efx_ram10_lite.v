`ifndef EFX_RAM10_LITE_V
`define EFX_RAM10_LITE_V
`timescale 1ns/1ps
// Lightweight behavioural equivalent of Titanium EFX_RAM10 (simple dual-port,
// independent WCLK/RCLK). Used only by the Icarus regression; synthesis maps
// the device primitive. Covers the width/depth pairs this project instantiates:
//   1 -> 8192x1, 2 -> 4096x2, 4 -> 2048x4, 5 -> 2048x5,
//   8 -> 1024x8, 10 -> 1024x10, 16 -> 512x16, 20 -> 512x20.
// WRITE_MODE is READ_FIRST like the inferred memories it replaces. WE is one
// write strobe in bit 0 for narrow widths and two byte-group enables for 16/20.
// Addresses are 13 bits (the widest mode); unused high bits are ignored.
module EFX_RAM10 #(
 parameter [0:0] WCLK_POLARITY=1'b1,WCLKE_POLARITY=1'b1,WADDREN_POLARITY=1'b1,
 parameter [0:0] RCLK_POLARITY=1'b1,RE_POLARITY=1'b1,RST_POLARITY=1'b1,RADDREN_POLARITY=1'b1,
 parameter [1:0] WE_POLARITY=2'b11,
 parameter READ_WIDTH=8,WRITE_WIDTH=8,
 parameter [0:0] OUTPUT_REG=1'b0,
 parameter WRITE_MODE="READ_FIRST",
 parameter RESET_RAM="NONE",RESET_OUTREG="NONE"
)(
 input WCLK,input [1:0] WE,input WCLKE,input WADDREN,
 input [WRITE_WIDTH-1:0] WDATA,input [12:0] WADDR,
 input RCLK,input RE,input RST,input RADDREN,
 output [READ_WIDTH-1:0] RDATA,input [12:0] RADDR
);
localparam DEPTH = (WRITE_WIDTH==1 || READ_WIDTH==1) ? 8192 :
                   (WRITE_WIDTH==2 || READ_WIDTH==2) ? 4096 :
                   (WRITE_WIDTH==4 || WRITE_WIDTH==5 ||
                    READ_WIDTH==4  || READ_WIDTH==5)  ? 2048 :
                   (WRITE_WIDTH<=10 && READ_WIDTH<=10) ? 1024 : 512;
localparam AW = (DEPTH==8192)?13:(DEPTH==4096)?12:(DEPTH==2048)?11:(DEPTH==1024)?10:9;
localparam DW = (WRITE_WIDTH>READ_WIDTH)?WRITE_WIDTH:READ_WIDTH;
reg [DW-1:0] mem [0:DEPTH-1];
reg [READ_WIDTH-1:0] rq;
reg [READ_WIDTH-1:0] r_out;
integer i;
initial begin
 for(i=0;i<DEPTH;i=i+1) mem[i]={DW{1'b0}};
 rq=0; r_out=0;
end
wire [1:0] we_eff = WCLKE ? (WE_POLARITY ? WE : ~WE) : 2'b00;
wire [AW-1:0] wa = WADDR[AW-1:0];
wire [AW-1:0] ra = RADDR[AW-1:0];
always @(posedge WCLK) begin
 if(we_eff!=2'b00) begin
  if(WRITE_WIDTH==16) begin
   if(we_eff[0]) mem[wa][7:0]  <= WDATA[7:0];
   if(we_eff[1]) mem[wa][15:8] <= WDATA[15:8];
  end else if(WRITE_WIDTH==20) begin
   if(we_eff[0]) mem[wa][9:0]  <= WDATA[9:0];
   if(we_eff[1]) mem[wa][19:10]<= WDATA[19:10];
  end else begin
   mem[wa] <= WDATA;
  end
 end
end
always @(posedge RCLK) begin
 if(RST) begin rq <= 0; r_out <= 0; end
 else if(RE) rq <= mem[ra][READ_WIDTH-1:0];
end
generate
 if(OUTPUT_REG) begin: g_outreg
  always @(posedge RCLK) if(!RST) r_out <= rq;
  assign RDATA = r_out;
 end else begin: g_comb
  assign RDATA = rq;
 end
endgenerate
endmodule
`endif
