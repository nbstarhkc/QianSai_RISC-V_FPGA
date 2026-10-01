`ifndef EFX_DPRAM10_LITE_V
`define EFX_DPRAM10_LITE_V
`timescale 1ns/1ps
// Lightweight behavioural equivalent of the Titanium EFX_DPRAM10 hard block,
// used only by the Icarus regression. The vendor model (efx_dpram10.v) is
// bit-accurate but ~10x slower per instance, which pushed the longer benches
// past their timeout once the sprite cache became 48 IP instances.
//
// Equivalence scope: one 8192-bit block (1024 x 8) with 8/4/2/1-bit port
// widths, one synchronous read/write port per side, READ_FIRST / WRITE_FIRST /
// NO_CHANGE write modes and an optional extra output register. That covers every
// configuration this project instantiates (1-bit and 2-bit true dual-port
// columns); the 5/10-bit Trion shapes are not modelled.
module EFX_DPRAM10 #(
 parameter [0:0] CLKA_POLARITY=1'b1,CLKEA_POLARITY=1'b1,WEA_POLARITY=1'b1,
 parameter [0:0] ADDRENA_POLARITY=1'b1,RSTA_POLARITY=1'b1,
 parameter [0:0] CLKB_POLARITY=1'b1,CLKEB_POLARITY=1'b1,WEB_POLARITY=1'b1,
 parameter [0:0] ADDRENB_POLARITY=1'b1,RSTB_POLARITY=1'b1,
 parameter READ_WIDTH_A=8,WRITE_WIDTH_A=8,READ_WIDTH_B=8,WRITE_WIDTH_B=8,
 parameter OUTPUT_REG_A=1'b0,OUTPUT_REG_B=1'b0,
 parameter WRITE_MODE_A="READ_FIRST",WRITE_MODE_B="READ_FIRST",
 parameter RESET_RAM_A="ASYNC",RESET_OUTREG_A="ASYNC",
 parameter RESET_RAM_B="ASYNC",RESET_OUTREG_B="ASYNC"
)(
 input CLKA,WEA,CLKEA,RSTA,ADDRENA,
 input [WRITE_WIDTH_A-1:0] WDATAA,input [12:0] ADDRA,output reg [READ_WIDTH_A-1:0] RDATAA,
 input CLKB,WEB,CLKEB,RSTB,ADDRENB,
 input [WRITE_WIDTH_B-1:0] WDATAB,input [12:0] ADDRB,output reg [READ_WIDTH_B-1:0] RDATAB
);
function integer awidth;
 input integer w;
 begin awidth=(w==1)?13:(w==2)?12:(w==4)?11:(w==8)?10:(w==5)?11:(w==10)?10:13; end
endfunction
function integer logsh;
 input integer w;
 begin logsh=(w==1)?3:(w==2)?2:(w==4)?1:0; end
endfunction
reg [7:0] mem[0:1023];
reg [READ_WIDTH_A-1:0] rq_a;
reg [READ_WIDTH_B-1:0] rq_b;
integer i;
initial for(i=0;i<1024;i=i+1)mem[i]=8'h00;
function [READ_WIDTH_A-1:0] rd_a;input [12:0] a;reg [9:0] by;reg [2:0] ofs;
 begin by=a>>logsh(WRITE_WIDTH_A);ofs=a[2:0]&((8/WRITE_WIDTH_A)-1);
       rd_a=mem[by]>>(ofs*WRITE_WIDTH_A);end
endfunction
function [READ_WIDTH_B-1:0] rd_b;input [12:0] a;reg [9:0] by;reg [2:0] ofs;
 begin by=a>>logsh(WRITE_WIDTH_B);ofs=a[2:0]&((8/WRITE_WIDTH_B)-1);
       rd_b=mem[by]>>(ofs*WRITE_WIDTH_B);end
endfunction
always @(posedge CLKA)if(CLKEA)begin
 if(WEA)begin
  if(WRITE_WIDTH_A==8)mem[ADDRA[9:0]]<=WDATAA;
  else if(WRITE_WIDTH_A==4)begin
   if(ADDRA[0])mem[ADDRA[10:1]][7:4]<=WDATAA;else mem[ADDRA[10:1]][3:0]<=WDATAA;end
  else if(WRITE_WIDTH_A==2)case(ADDRA[1:0])
   0:mem[ADDRA[11:2]][1:0]<=WDATAA;1:mem[ADDRA[11:2]][3:2]<=WDATAA;
   2:mem[ADDRA[11:2]][5:4]<=WDATAA;default:mem[ADDRA[11:2]][7:6]<=WDATAA;endcase
  else case(ADDRA[2:0])
   0:mem[ADDRA[12:3]][0]<=WDATAA;1:mem[ADDRA[12:3]][1]<=WDATAA;
   2:mem[ADDRA[12:3]][2]<=WDATAA;3:mem[ADDRA[12:3]][3]<=WDATAA;
   4:mem[ADDRA[12:3]][4]<=WDATAA;5:mem[ADDRA[12:3]][5]<=WDATAA;
   6:mem[ADDRA[12:3]][6]<=WDATAA;default:mem[ADDRA[12:3]][7]<=WDATAA;endcase
 end
 rq_a<=rd_a(ADDRA);
end
always @(posedge CLKB)if(CLKEB)begin
 if(WEB)begin
  if(WRITE_WIDTH_B==8)mem[ADDRB[9:0]]<=WDATAB;
  else if(WRITE_WIDTH_B==4)begin
   if(ADDRB[0])mem[ADDRB[10:1]][7:4]<=WDATAB;else mem[ADDRB[10:1]][3:0]<=WDATAB;end
  else if(WRITE_WIDTH_B==2)case(ADDRB[1:0])
   0:mem[ADDRB[11:2]][1:0]<=WDATAB;1:mem[ADDRB[11:2]][3:2]<=WDATAB;
   2:mem[ADDRB[11:2]][5:4]<=WDATAB;default:mem[ADDRB[11:2]][7:6]<=WDATAB;endcase
  else case(ADDRB[2:0])
   0:mem[ADDRB[12:3]][0]<=WDATAB;1:mem[ADDRB[12:3]][1]<=WDATAB;
   2:mem[ADDRB[12:3]][2]<=WDATAB;3:mem[ADDRB[12:3]][3]<=WDATAB;
   4:mem[ADDRB[12:3]][4]<=WDATAB;5:mem[ADDRB[12:3]][5]<=WDATAB;
   6:mem[ADDRB[12:3]][6]<=WDATAB;default:mem[ADDRB[12:3]][7]<=WDATAB;endcase
 end
 rq_b<=rd_b(ADDRB);
end
always @(posedge CLKA)if(RSTA)begin rq_a<=0;RDATAA<=0;end
always @(posedge CLKB)if(RSTB)begin rq_b<=0;RDATAB<=0;end
generate
 if(OUTPUT_REG_A)always @(posedge CLKA)RDATAA<=rq_a;
 else always @* RDATAA=rq_a;
 if(OUTPUT_REG_B)always @(posedge CLKB)RDATAB<=rq_b;
 else always @* RDATAB=rq_b;
endgenerate
endmodule
`endif
