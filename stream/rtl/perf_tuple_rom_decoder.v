`timescale 1ns/1ps
// Thin ID8 -> ARGB64 adapter for unmodified perf_span_stream(MEM_PIXELS=2).
// req_addr is a TWO-PIXEL word index. id_req_addr indexes EIGHT-ID words:
// byte0=id(pixel 8*n), byte7=id(pixel 8*n+7), low ARGB32=even pixel.
// id RAM MUST register valid/data exactly one clock after accepted request.
// Responses have NO ready. Select and two small combinational palette reads
// follow that RAM register; there is intentionally NO second output register.
// Consumer sees the same one-cycle memory boundary, at two pixels/clock.
// This contract needs a combinational LUT/register palette, NOT synchronous
// BRAM palette. The only storage here is TUPLE_COUNT*4*32 palette bits plus
// one request's metadata; no source/template/run pre-expansion or ID cache.
// cfg accepted only when no request is offered and no response is pending.
// Load ALL used entries before requesting; cfg does not initialize via reset.
// Parent must keep palette immutable for an active span and share reset with
// span + ID RAM. Color is captured per accepted request (four REAL ARGBs).
// Invalid ID produces transparent ARGB0 in its own lane, never compaction.
// fault is sticky until reset. req/rsp must not be used during reset.
module perf_tuple_rom_decoder #(
 parameter integer TUPLE_COUNT=29
)(
 input wire clk, input wire reset,
 input wire req_valid, output wire req_ready,
 input wire [31:0] req_addr, input wire [1:0] req_color,
 output wire rsp_valid, output wire [63:0] rsp_data,
 output wire id_req_valid, input wire id_req_ready,
 output wire [31:0] id_req_addr,
 input wire id_rsp_valid, input wire [63:0] id_rsp_data,
 input wire cfg_valid, output wire cfg_ready,
 input wire [7:0] cfg_tuple_id, input wire [1:0] cfg_color,
 input wire [31:0] cfg_argb,
 output reg fault
);
reg [31:0] palette[0:TUPLE_COUNT*4-1];
reg pending;
reg [1:0] pair_sel, color_sel;
assign req_ready=!reset && id_req_ready;
assign id_req_valid=!reset && req_valid;
assign id_req_addr=req_addr>>2;
assign cfg_ready=!reset && !req_valid && !pending;
wire accept=req_valid&&req_ready;
wire [7:0] id0=id_rsp_data[(pair_sel*16)+:8];
wire [7:0] id1=id_rsp_data[(pair_sel*16+8)+:8];
wire [31:0] argb0=(id0<TUPLE_COUNT)?palette[id0*4+color_sel]:32'b0;
wire [31:0] argb1=(id1<TUPLE_COUNT)?palette[id1*4+color_sel]:32'b0;
assign rsp_valid=!reset && pending && id_rsp_valid;
assign rsp_data={argb1,argb0};
always @(posedge clk)begin
 if(reset)begin pending<=0;pair_sel<=0;color_sel<=0;fault<=0;end
 else begin
  pending<=accept;
  if(accept)begin pair_sel<=req_addr[1:0];color_sel<=req_color;end
  if(cfg_valid&&cfg_ready)begin
   if(cfg_tuple_id<TUPLE_COUNT)palette[cfg_tuple_id*4+cfg_color]<=cfg_argb;
   else fault<=1;
  end
  if(id_rsp_valid!=pending)fault<=1;
  if(rsp_valid && (id0>=TUPLE_COUNT || id1>=TUPLE_COUNT))fault<=1;
 end
end
`ifndef SYNTHESIS
initial if(TUPLE_COUNT<1||TUPLE_COUNT>256)$fatal(1,"TUPLE_COUNT must fit ID8");
`endif
endmodule
