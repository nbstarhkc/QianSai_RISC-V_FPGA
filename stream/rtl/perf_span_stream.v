`timescale 1ns/1ps
// Isolated template-span reader, NOT a DDR engine or compositor.
// Command lengths and descriptor lengths are PIXELS, never AXI AWLEN.
// payload_addr is a 32-bit PIXEL INDEX. mem_req_addr is a WORD INDEX:
// MEM_PIXELS=2 packs even pixel in [31:0], odd pixel in [63:32].
// RGBA storage follows existing pixel_operator ARGB8888: alpha=[31:24].
// mem request ready/valid; response valid/data MUST arrive one clock after
// accepted request, in order, with no response backpressure. Reset must also
// flush/reset the memory response pipeline. Four beat slots reserve space for
// every in-flight response. Output addresses are byte addresses (not aligned
// 64-bit bus words); lane1, when present, belongs to pix_dst_addr+4.
// A transparent pixel retains its address/data and has four zero Wmask bits.
// One command at a time preserves span/sprite order, including overlap.
// Invalid len (outside 1..64) completes with done_error and no descriptor/read.
// Invisible commands complete with no descriptor/read and no error.
module perf_span_stream #(
 parameter integer MEM_PIXELS=2,
 parameter integer OUTPUT_PIXELS=2,
 parameter integer SCREEN_WIDTH=640,
 parameter integer SCREEN_HEIGHT=360,
 parameter integer DST_STRIDE_BYTES=2560
)(
 input wire clk, input wire reset,
 input wire cmd_valid, output wire cmd_ready,
 input wire signed [15:0] cmd_origin_x, cmd_origin_y,
 input wire signed [15:0] cmd_dx, cmd_dy,
 input wire [6:0] cmd_len,
 input wire [31:0] cmd_payload_addr, cmd_dst_base,
 input wire cmd_key_en, input wire [23:0] cmd_key_rgb,
 output wire desc_valid, input wire desc_ready,
 output wire [31:0] desc_dst_addr, output wire [6:0] desc_pixel_count,
 output wire mem_req_valid, input wire mem_req_ready,
 output wire [31:0] mem_req_addr,
 input wire mem_rsp_valid, input wire [MEM_PIXELS*32-1:0] mem_rsp_data,
 output wire pix_valid, input wire pix_ready,
 output wire [31:0] pix_dst_addr, output wire [63:0] pix_src_rgba,
 output wire [1:0] pix_pixel_count, output wire [7:0] pix_wmask,
 output wire pix_last,
 output reg done_valid, output reg done_error
);
localparam IDLE=0, DESC=1, RUN=2;
reg [1:0] state;
reg [31:0] start_dst, next_dst, next_src;
reg [6:0] total, remaining;
reg key_en; reg [23:0] key_rgb;
reg [2:0] used;
reg [1:0] rdptr, wrptr;
reg pending, pending_odd, pending_last;
reg [1:0] pending_count;
reg [31:0] pending_dst;
reg [63:0] fifo_data[0:3];
reg [31:0] fifo_dst[0:3];
reg [1:0] fifo_count[0:3];
reg fifo_last[0:3];
// Explicit sign extension prevents overflow at +/-32768 origins and deltas.
wire signed [17:0] xsum=$signed({{2{cmd_origin_x[15]}},cmd_origin_x})+
                             $signed({{2{cmd_dx[15]}},cmd_dx});
wire signed [17:0] ysum=$signed({{2{cmd_origin_y[15]}},cmd_origin_y})+
                             $signed({{2{cmd_dy[15]}},cmd_dy});
integer left_skip, clipped_x, clipped_len;
always @* begin
 left_skip=0; clipped_x=xsum; clipped_len=cmd_len;
 if(xsum<0)begin left_skip=-xsum; clipped_x=0; clipped_len=cmd_len-left_skip; end
 if(clipped_x+clipped_len>SCREEN_WIDTH)clipped_len=SCREEN_WIDTH-clipped_x;
end
assign cmd_ready=state==IDLE;
assign desc_valid=state==DESC;
assign desc_dst_addr=start_dst;
assign desc_pixel_count=total;
wire [1:0] issue_count=(MEM_PIXELS==2 && OUTPUT_PIXELS==2 &&
                         !next_src[0] && remaining>=2)?2:1;
// Conservative reservation: a slot stays reserved from request to FIFO pop.
assign mem_req_valid=state==RUN && remaining!=0 && (used+{2'b0,pending}<4);
assign mem_req_addr=(MEM_PIXELS==2)?(next_src>>1):next_src;
wire issue=mem_req_valid&&mem_req_ready;
wire pop=pix_valid&&pix_ready;
wire push=pending&&mem_rsp_valid;
assign pix_valid=state==RUN && used!=0;
assign pix_dst_addr=fifo_dst[rdptr];
assign pix_src_rgba=fifo_data[rdptr];
assign pix_pixel_count=fifo_count[rdptr];
assign pix_last=fifo_last[rdptr];
wire [31:0] p0=pix_src_rgba[31:0], p1=pix_src_rgba[63:32];
wire write0=p0[31:24]!=0 && !(key_en && p0[23:0]==key_rgb);
wire write1=p1[31:24]!=0 && !(key_en && p1[23:0]==key_rgb);
assign pix_wmask={{4{pix_pixel_count==2 && write1}},{4{write0}}};
wire [63:0] response_extended={{(64-MEM_PIXELS*32){1'b0}},mem_rsp_data};
always @(posedge clk)begin
 if(reset)begin
  state<=IDLE; done_valid<=0; done_error<=0; used<=0;rdptr<=0;wrptr<=0;
  pending<=0;pending_odd<=0;pending_last<=0;pending_count<=0;pending_dst<=0;
  start_dst<=0;next_dst<=0;next_src<=0;total<=0;remaining<=0;key_en<=0;key_rgb<=0;
 end else begin
  done_valid<=0;done_error<=0;
  pending<=issue;
  if(issue)begin
   pending_odd<=MEM_PIXELS==2 && next_src[0];pending_count<=issue_count;
   pending_dst<=next_dst;pending_last<=remaining==issue_count;
   next_src<=next_src+issue_count;next_dst<=next_dst+issue_count*4;
   remaining<=remaining-issue_count;
  end
  if(push)begin
   fifo_data[wrptr]<=pending_odd?{32'b0,response_extended[63:32]}:
                      (pending_count==1?{32'b0,response_extended[31:0]}:response_extended);
   fifo_dst[wrptr]<=pending_dst;fifo_count[wrptr]<=pending_count;
   fifo_last[wrptr]<=pending_last;wrptr<=wrptr+1'b1;
  end
  if(pop)rdptr<=rdptr+1'b1;
  case({push,pop})
   2'b10:used<=used+1'b1;
   2'b01:used<=used-1'b1;
   default:;
  endcase
  if(state==IDLE && cmd_valid)begin
   if(cmd_len==0 || cmd_len>64)begin done_valid<=1;done_error<=1;end
   else if(ysum<0 || ysum>=SCREEN_HEIGHT || clipped_len<=0 || clipped_x>=SCREEN_WIDTH)done_valid<=1;
   else begin
    start_dst<=cmd_dst_base+ysum*DST_STRIDE_BYTES+clipped_x*4;
    next_dst<=cmd_dst_base+ysum*DST_STRIDE_BYTES+clipped_x*4;
    next_src<=cmd_payload_addr+left_skip;
    total<=clipped_len;remaining<=clipped_len;key_en<=cmd_key_en;key_rgb<=cmd_key_rgb;
    state<=DESC;
   end
  end
  if(state==DESC && desc_ready)state<=RUN;
  if(pop && pix_last)begin state<=IDLE;done_valid<=1;end
 end
end
`ifndef SYNTHESIS
initial begin
 if((MEM_PIXELS!=1 && MEM_PIXELS!=2)||(OUTPUT_PIXELS!=1 && OUTPUT_PIXELS!=2))
  $fatal(1,"MEM_PIXELS/OUTPUT_PIXELS must be 1 or 2");
end
always @(posedge clk)if(!reset)begin
 if(mem_rsp_valid!==pending)$fatal(1,"memory response must be exactly one cycle after request");
 if(push && used==4 && !pop)$fatal(1,"response reservation overflow");
end
`endif
endmodule
