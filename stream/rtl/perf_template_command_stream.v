`timescale 1ns/1ps
// shape0_tuple_rom_v1 parser. Only the current ID8 bank resides externally.
// Descriptor 16B <IIHhhH>, blob at512, header <BBH> then count ID bytes.
// ROM address is a 64-bit WORD index; response is exactly one cycle after
// handshake, no rsp ready. Parser stores only descriptor/header, not ID payload.
// PREFETCH=0 retains serialized fallback. PREFETCH=1 parses ONE next run while
// the previous span is in flight, never issuing its command before completion.
// Shared-port parent arbitrates rom_req_ready and MUST tag each accepted ROM
// request's owner until its fixed-one-cycle response. Parent may withhold ready
// until tuple payload consumption is done, overlapping only blitter B wait.
// No extra port/array/cache: the normal header/command registers hold lookahead.
// Last sprite completion and errors drain any accepted parser ROM response.
// This also allows parent to arbitrate one shared ROM between parser and tuple decoder.
// cmd_payload_addr is an absolute ROM BYTE index == an ID8 pixel index. Parent
// must expose the SAME full ROM image to tuple decoder, not a headerless ID array.
// Color stays fixed through sprite completion. Parent loads palette separately.
// Parser clips before submission (176<=x<464 by default); unmodified span's
// 640x360 clipping is then redundant. done is a pulse, not ready/valid.
// A descriptor/header/bounds fault terminates sprite with done_error.
module perf_template_command_stream #(
 parameter integer RUN_BLOB_OFFSET=512,
 parameter integer RUN_LIMIT=6360,
 parameter integer CLIP_X0=176, CLIP_X1=464,
 parameter integer CLIP_Y0=0, CLIP_Y1=360,
 parameter integer PREFETCH=0
)(
 input wire clk,reset,
 input wire sprite_valid,output wire sprite_ready,
 input wire signed [15:0] sprite_origin_x,sprite_origin_y,
 input wire [4:0] sprite_angle_index,input wire [1:0] sprite_color,
 input wire [31:0] sprite_dst_base,
 output wire rom_req_valid,input wire rom_req_ready,output wire [31:0] rom_req_addr,
 input wire rom_rsp_valid,input wire [63:0] rom_rsp_data,
 output wire cmd_valid,input wire cmd_ready,
 output wire signed [15:0] cmd_origin_x,cmd_origin_y,cmd_dx,cmd_dy,
 output wire [6:0] cmd_len,output wire [31:0] cmd_payload_addr,cmd_dst_base,
 output wire [1:0] cmd_color,output wire cmd_key_en,output wire [23:0] cmd_key_rgb,
 input wire span_done_valid,span_done_error,
 output reg done_valid,done_error
);
localparam IDLE=0,D0=1,D0W=2,D1=3,D1W=4,DP=5,H0=6,H0W=7,H1=8,H1W=9,HP=10,EMIT=11,SW=12,NEXT=13,FINISH=14;
reg span_busy, deferred_error;
reg [3:0] state;
reg [127:0] descriptor,header_window;
reg [4:0] angle;
reg signed [15:0] ox,oy,crop_dx,crop_dy,out_dx,out_dy;
reg [1:0] color;
reg [31:0] dst,run_ptr,run_end,payload;
reg [15:0] runs_left,raw_count;
reg [6:0] out_len;
wire [31:0] header=header_window>>(run_ptr[2:0]*8);
wire [31:0] relative_offset=descriptor[31:0],run_bytes=descriptor[63:32];
integer tx,ty,skip,n,dxwide,dywide;
always @* begin
 dxwide=$signed(crop_dx)+$signed({1'b0,header[15:8]});
 dywide=$signed(crop_dy)+$signed({1'b0,header[7:0]});
 tx=$signed(ox)+dxwide;ty=$signed(oy)+dywide;
 skip=0;n=header[31:16];
 if(tx<CLIP_X0)begin skip=CLIP_X0-tx;n=n-skip;end
 if(tx+skip+n>CLIP_X1)n=CLIP_X1-tx-skip;
end
assign sprite_ready=state==IDLE;
assign rom_req_valid=state==D0||state==D1||state==H0||state==H1;
assign rom_req_addr=state==D0?{26'b0,angle,1'b0}:state==D1?({26'b0,angle,1'b0}+1):
                     state==H1?((run_ptr>>3)+1):(run_ptr>>3);
assign cmd_valid=state==EMIT && !span_busy && !deferred_error;
assign cmd_origin_x=ox;assign cmd_origin_y=oy;
assign cmd_dx=out_dx;assign cmd_dy=out_dy;assign cmd_len=out_len;
assign cmd_payload_addr=payload;assign cmd_dst_base=dst;assign cmd_color=color;
assign cmd_key_en=0;assign cmd_key_rgb=0;
task fail;begin state<=FINISH;deferred_error<=1;end endtask
always @(posedge clk)begin
 if(reset)begin
  state<=IDLE;span_busy<=0;deferred_error<=0;done_valid<=0;done_error<=0;descriptor<=0;header_window<=0;
  angle<=0;ox<=0;oy<=0;color<=0;dst<=0;crop_dx<=0;crop_dy<=0;
  out_dx<=0;out_dy<=0;out_len<=0;payload<=0;run_ptr<=0;run_end<=0;runs_left<=0;raw_count<=0;
 end else begin
  done_valid<=0;done_error<=0;
  if(span_busy && span_done_valid)begin
   span_busy<=0;
   if(span_done_error)deferred_error<=1;
  end
  case(state)
   IDLE:if(sprite_valid)begin deferred_error<=0;ox<=sprite_origin_x;oy<=sprite_origin_y;angle<=sprite_angle_index;
    color<=sprite_color;dst<=sprite_dst_base;state<=D0;end
   D0:if(rom_req_ready)state<=D0W;
   D0W:if(rom_rsp_valid)begin descriptor[63:0]<=rom_rsp_data;state<=D1;end
   D1:if(rom_req_ready)state<=D1W;
   D1W:if(rom_rsp_valid)begin descriptor[127:64]<=rom_rsp_data;state<=DP;end
   DP:begin
    if(descriptor[127:112]!=0 || relative_offset>RUN_LIMIT-RUN_BLOB_OFFSET ||
       run_bytes>RUN_LIMIT-RUN_BLOB_OFFSET-relative_offset ||
       (descriptor[79:64]==0 && run_bytes!=0))fail;
    else begin
     crop_dx<=descriptor[95:80];crop_dy<=descriptor[111:96];
     run_ptr<=RUN_BLOB_OFFSET+relative_offset;run_end<=RUN_BLOB_OFFSET+relative_offset+run_bytes;
     runs_left<=descriptor[79:64];
     if(descriptor[79:64]==0)begin state<=IDLE;done_valid<=1;end
     else if(run_bytes<4)fail;
     else state<=H0;
    end
   end
   H0:if(rom_req_ready)state<=H0W;
   H0W:if(rom_rsp_valid)begin header_window<={64'b0,rom_rsp_data};
    if(run_ptr[2:0]>4)state<=H1;else state<=HP;end
   H1:if(rom_req_ready)state<=H1W;
   H1W:if(rom_rsp_valid)begin header_window[127:64]<=rom_rsp_data;state<=HP;end
   HP:begin
    if(header[31:16]==0 || header[31:16]>64 || run_ptr+4+header[31:16]>run_end ||
       (n>0 && ty>=CLIP_Y0 && ty<CLIP_Y1 &&
        (dxwide+skip < -32768 || dxwide+skip>32767 || dywide < -32768 || dywide>32767)))fail;
    else begin
     raw_count<=header[31:16];out_dx<=dxwide+skip;out_dy<=dywide;
     out_len<=n;payload<=run_ptr+4+skip;
     if(n<=0 || ty<CLIP_Y0 || ty>=CLIP_Y1)state<=NEXT;
     else state<=EMIT;
    end
   end
   EMIT:if(deferred_error)state<=FINISH;
    else if(cmd_valid&&cmd_ready)begin
     span_busy<=1;
     if(PREFETCH!=0)state<=NEXT;else state<=SW;
    end
   SW:if(span_done_valid)begin if(span_done_error)fail;else state<=NEXT;end
   NEXT:begin
    run_ptr<=run_ptr+4+raw_count;runs_left<=runs_left-1;
    if(runs_left==1)begin
     if(run_ptr+4+raw_count!=run_end)fail;
     else state<=FINISH;
    end else if(run_ptr+4+raw_count+4>run_end)fail;
    else if(deferred_error)state<=FINISH;
    else state<=H0;
   end
   FINISH:if(!span_busy)begin state<=IDLE;done_valid<=1;done_error<=deferred_error;end
   default:fail;
  endcase
 end
end
endmodule
