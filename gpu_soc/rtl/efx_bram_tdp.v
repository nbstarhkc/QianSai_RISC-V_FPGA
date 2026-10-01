`ifndef EFX_BRAM_TDP_V
`define EFX_BRAM_TDP_V
`timescale 1ns/1ps
// Efinix efx_bram true dual-port RAM, generated with the IP Manager's own
// decomposition for the two sprite-cache geometries:
//   8192 x 32  -> 32 columns x EFX_DPRAM10 (1-bit wide, 13-bit address) = 32 M9K
//   4096 x 32  -> 16 columns x EFX_DPRAM10 (2-bit wide, 12-bit address) = 16 M9K
// (efx_map_ramest / the efx_bram generator both report exactly these numbers, so
// the cache keeps its 48-block footprint while gaining a real second read port.)
// Port A is read/write (preload writes, sampling reads), port B is read-only.
// READ_FIRST matches the previous inferred behaviour; the RAM is a cache whose
// contents are always written before use, so no reset/init is required.
module efx_bram_tdp_8192x32(
 input wire clk,
 input wire we_a,input wire [12:0] addr_a,input wire [31:0] wdata_a,output wire [31:0] rdata_a,
 input wire we_b,input wire [12:0] addr_b,input wire [31:0] wdata_b,output wire [31:0] rdata_b
);
genvar g;
generate for(g=0;g<32;g=g+1)begin: col
 EFX_DPRAM10 #(
  .READ_WIDTH_A(1),.WRITE_WIDTH_A(1),.READ_WIDTH_B(1),.WRITE_WIDTH_B(1),
  .OUTPUT_REG_A(1'b0),.OUTPUT_REG_B(1'b0),
  .WRITE_MODE_A("READ_FIRST"),.WRITE_MODE_B("READ_FIRST"),
  .RESET_RAM_A("NONE"),.RESET_OUTREG_A("NONE"),
  .RESET_RAM_B("NONE"),.RESET_OUTREG_B("NONE")
 ) u_col(
  .CLKA(clk),.WEA(we_a),.CLKEA(1'b1),.RSTA(1'b0),.ADDRENA(1'b1),
  .WDATAA(wdata_a[g]),.ADDRA(addr_a),.RDATAA(rdata_a[g]),
  .CLKB(clk),.WEB(we_b),.CLKEB(1'b1),.RSTB(1'b0),.ADDRENB(1'b1),
  .WDATAB(wdata_b[g]),.ADDRB(addr_b),.RDATAB(rdata_b[g])
 );
end endgenerate
endmodule

module efx_bram_tdp_4096x32(
 input wire clk,
 input wire we_a,input wire [11:0] addr_a,input wire [31:0] wdata_a,output wire [31:0] rdata_a,
 input wire we_b,input wire [11:0] addr_b,input wire [31:0] wdata_b,output wire [31:0] rdata_b
);
genvar h;
generate for(h=0;h<16;h=h+1)begin: col
 EFX_DPRAM10 #(
  .READ_WIDTH_A(2),.WRITE_WIDTH_A(2),.READ_WIDTH_B(2),.WRITE_WIDTH_B(2),
  .OUTPUT_REG_A(1'b0),.OUTPUT_REG_B(1'b0),
  .WRITE_MODE_A("READ_FIRST"),.WRITE_MODE_B("READ_FIRST"),
  .RESET_RAM_A("NONE"),.RESET_OUTREG_A("NONE"),
  .RESET_RAM_B("NONE"),.RESET_OUTREG_B("NONE")
 ) u_col(
  .CLKA(clk),.WEA(we_a),.CLKEA(1'b1),.RSTA(1'b0),.ADDRENA(1'b1),
  .WDATAA(wdata_a[2*h+1:2*h]),.ADDRA(addr_a),.RDATAA(rdata_a[2*h+1:2*h]),
  .CLKB(clk),.WEB(we_b),.CLKEB(1'b1),.RSTB(1'b0),.ADDRENB(1'b1),
  .WDATAB(wdata_b[2*h+1:2*h]),.ADDRB(addr_b),.RDATAB(rdata_b[2*h+1:2*h])
 );
end endgenerate
endmodule
`endif

// P2 RAM-budget shrink: 2048 x 32 = 8 columns x EFX_DPRAM10 (4-bit wide,
// 11-bit address, 8 Kb of each 10 Kb block) = 8 M9K. Holds the sprite cache's
// eight <=256-pixel entries (16x16 bullet shapes) instead of <=1024.
module efx_bram_tdp_2048x32(
 input wire clk,
 input wire we_a,input wire [10:0] addr_a,input wire [31:0] wdata_a,output wire [31:0] rdata_a,
 input wire we_b,input wire [10:0] addr_b,input wire [31:0] wdata_b,output wire [31:0] rdata_b
);
genvar s;
generate for(s=0;s<8;s=s+1)begin: col
 EFX_DPRAM10 #(
  .READ_WIDTH_A(4),.WRITE_WIDTH_A(4),.READ_WIDTH_B(4),.WRITE_WIDTH_B(4),
  .OUTPUT_REG_A(1'b0),.OUTPUT_REG_B(1'b0),
  .WRITE_MODE_A("READ_FIRST"),.WRITE_MODE_B("READ_FIRST"),
  .RESET_RAM_A("NONE"),.RESET_OUTREG_A("NONE"),
  .RESET_RAM_B("NONE"),.RESET_OUTREG_B("NONE")
 ) u_col(
  .CLKA(clk),.WEA(we_a),.CLKEA(1'b1),.RSTA(1'b0),.ADDRENA(1'b1),
  .WDATAA(wdata_a[4*s+3:4*s]),.ADDRA(addr_a),.RDATAA(rdata_a[4*s+3:4*s]),
  .CLKB(clk),.WEB(we_b),.CLKEB(1'b1),.RSTB(1'b0),.ADDRENB(1'b1),
  .WDATAB(wdata_b[4*s+3:4*s]),.ADDRB(addr_b),.RDATAB(rdata_b[4*s+3:4*s])
 );
end endgenerate
endmodule
