`timescale 1ns/1ps
`include "efx_bram_sdp.v"
// Bounded, atomic-admission op4 scheduler with compact hardware bbox pruning.
// USE_METADATA=1 bounds tile traversal by batch bbox; per-sprite synchronous
// 32bit tile bboxes reject misses BEFORE reading 20 descriptor words. Matching
// references remain in original input order, with no CPU sorting.
// USE_METADATA=0 retains full-screen tile x descriptor scan for reference A/B.
// Still O(bbox_tiles * sprites), NOT a final optimized bin/list implementation.
// PIPE_REPLAY=1 issues one synchronous RAM word per cycle: the nine clip
// dependencies first, followed by eleven replay words overlapping clip/preload
// and EMIT. Per-word loaded bits prevent early replay under any target timing.
// PIPE_REPLAY=0 retains the two-cycle-per-word implementation for conservative
// A/B fallback. No cross-sprite cache, extra RAM, or batch interleaving.
// Input is a ready/valid stream of complete 20-word descriptors, in_last ONLY
// on word19 of the last sprite. batch_* snapshots framebuffer geometry first.
// A malformed/oversize batch is drained through in_last and rejected before
// ANY tile command. No next batch is accepted until batch_done is consumed.
// All descriptors must address rectangles inside this framebuffer and immutable
// textures outside the ENTIRE framebuffer (cross-tile read-after-write forbidden).
// TILE_W=16(default)/32; height is always16. cfg_tile_x/y are PIXEL origins,
// while internal bbox metadata stores tile indices using width-specific shift.
// Fixed PERF geometry: screen <=640x360, stride MUST equal FB_STRIDE.
// FB_STRIDE is an elaboration constant (default2560), not runtime arithmetic.
// dst/stride remain absolute/fullscreen; external target adapter maps addresses.
// out word19 acceptance is NOT rendering completion: core_done must follow it,
// and mean all destination transactions have retired. Only then may flush issue.
// Management done/error uses target's held ready/valid protocol. Runtime errors
// stop the batch (not rollback); admission errors have zero destination effects.
// MAX64: descriptor store 6 RAM10 + bbox metadata 2 = 8 RAM10 (8KiB physical).
// MAX256: descriptor store 20 RAM10 + metadata 2 = 22 RAM10; exceeds board budget.
// USE_METADATA=0 removes the two metadata RAM10. Target RAM is separate.
// 1024/2048 MUST use DDR backing, deliberately unsupported here. Only the
// current 20-word descriptor is registers; metadata is synchronous efx_bram.
module perf_tile_scheduler #(
 parameter integer MAX_SPRITES=64,
 parameter integer USE_METADATA=1,
 parameter integer FB_STRIDE=2560,
 parameter integer PIPE_REPLAY=1,
 parameter integer TILE_W=16
)(
 input wire clk, reset,
 input wire batch_valid, output wire batch_ready,
 input wire [31:0] batch_fb_base, batch_stride,
 input wire [15:0] batch_screen_width, batch_screen_height,
 input wire in_valid, output wire in_ready,
 input wire [31:0] in_data, input wire in_last,
 output wire batch_done_valid, input wire batch_done_ready,
 output reg batch_done_error,
 output wire cmd_valid, input wire cmd_ready, output wire cmd_flush,
 output reg [31:0] cfg_fb_base, cfg_stride,
 output reg [15:0] cfg_screen_width, cfg_screen_height,
 output reg [15:0] cfg_tile_x, cfg_tile_y,
 input wire target_done_valid, output wire target_done_ready,
 input wire target_done_error,
 output wire out_valid, input wire out_ready,
 output reg [4:0] out_idx, output wire [31:0] out_data,
 input wire core_done_valid, output wire core_done_ready,
 input wire core_done_error
);
localparam integer XSHIFT=(TILE_W==32)?5:4;
localparam integer BANKS=(MAX_SPRITES*20+511)/512;
localparam IDLE=0, RECEIVE=1, VALIDATE=2, LOAD_REQ=3, LOAD_GET=4,
 CLIP=5, PRELOAD=6, PREWAIT=7, EMIT=8, COREWAIT=9, FLUSH=10,
 FLWAIT=11, NEXT_TILE=12, FINISH=13, META_REQ=14, META_GET=15;
reg [3:0] state;
reg [7:0] min_tx,min_ty,max_tx,max_ty;
reg [31:0] d[0:19]; // one descriptor working set, not a sprite metadata array
reg [4:0] word_idx;
reg [8:0] count, scan;
reg [12:0] write_addr, read_addr;
// Dependency-first burst: geometry/UV first, then replay-only words while
// clip/preload/output execute. Tags track synchronous RAM bank crossings.
reg [4:0] issue_count, return_count, return_word;
reg [12:0] return_addr;
reg return_valid;
reg [19:0] loaded;
function [4:0] fetch_word;
 input [4:0] n;
 begin case(n)
  0:fetch_word=2;1:fetch_word=3;2:fetch_word=4;
  3:fetch_word=12;4:fetch_word=13;5:fetch_word=14;
  6:fetch_word=15;7:fetch_word=16;8:fetch_word=17;
  9:fetch_word=0;10:fetch_word=1;11:fetch_word=5;
  12:fetch_word=6;13:fetch_word=7;14:fetch_word=8;
  15:fetch_word=9;16:fetch_word=10;17:fetch_word=11;
  18:fetch_word=18;default:fetch_word=19;
 endcase end
endfunction
wire pipe_start=PIPE_REPLAY && state==LOAD_REQ;
wire pipe_issue=PIPE_REPLAY && (pipe_start ||
 (issue_count<20 && (state==LOAD_GET || state==CLIP ||
  state==PRELOAD || state==PREWAIT || state==EMIT)));
wire [4:0] issue_word=fetch_word(pipe_start?5'd0:issue_count);
wire [12:0] pipe_addr=read_addr+issue_word;
wire ram_read=PIPE_REPLAY?pipe_issue:state==LOAD_REQ;
wire [12:0] ram_addr=PIPE_REPLAY?pipe_addr:read_addr;
reg last_desc, reject_batch, tile_active;
reg [15:0] clip_w, clip_h;
reg [31:0] clip_dst, clip_u, clip_v;
wire [31:0] ram_q[0:BANKS-1];
wire store=state==RECEIVE && in_valid && in_ready && count<MAX_SPRITES;
genvar b;
generate for(b=0;b<BANKS;b=b+1)begin: bank
 efx_bram_sdp #(.WIDTH(32),.AW(9),.COLW(16)) descriptors(
  .clk(clk),.rclk(clk),.we(store && (write_addr>>9)==b),
  .we_byte(4'hf),.waddr(write_addr[8:0]),.wdata(in_data),
  .re(ram_read && (ram_addr>>9)==b),
  .raddr(ram_addr[8:0]),.rdata(ram_q[b]));
end endgenerate
initial begin
 if(MAX_SPRITES<1 || MAX_SPRITES>256 || FB_STRIDE<2560 ||
    FB_STRIDE>65532 || (FB_STRIDE%4)!=0 || (TILE_W!=16 && TILE_W!=32))begin
  $error("perf_tile_scheduler requires 1..256 sprites; larger batches need DDR backing");
  $finish;
 end
end
assign batch_ready=state==IDLE;
assign in_ready=state==RECEIVE;
assign batch_done_valid=state==FINISH;
assign cmd_valid=state==PRELOAD || state==FLUSH;
assign cmd_flush=state==FLUSH;
assign target_done_ready=state==PREWAIT || state==FLWAIT;
assign out_valid=state==EMIT && (!PIPE_REPLAY || loaded[out_idx]);
assign core_done_ready=state==COREWAIT;
assign out_data=out_idx==2?clip_dst:out_idx==3?{16'b0,clip_w}:
 out_idx==4?{16'b0,clip_h}:out_idx==12?clip_u:out_idx==13?clip_v:d[out_idx];
wire [63:0] batch_end={32'b0,batch_fb_base}+
 ({48'b0,batch_screen_height}-64'd1)*FB_STRIDE+
 ({48'b0,batch_screen_width}<<2);
wire bad_cfg=batch_fb_base[1:0]!=0 || batch_stride!=FB_STRIDE ||
 batch_screen_width==0 || batch_screen_width>640 ||
 batch_screen_height==0 || batch_screen_height>360 ||
 {16'b0,batch_screen_width}*32'd4>batch_stride ||
 batch_fb_base<32'h100000 || batch_end>64'h800000;
wire [31:0] offset=d[2]-cfg_fb_base;
// Elaborated constant divisor: never infer a runtime-configurable divider.
// Derive remainder from the SAME quotient; no separate dynamic modulo unit.
// Keep full32 admission decode so malformed offsets cannot alias valid pixels.
wire [31:0] sy=offset/FB_STRIDE;
wire [31:0] sx=(offset-sy*FB_STRIDE)>>2;
wire [63:0] fb_end={32'b0,cfg_fb_base}+
 ({48'b0,cfg_screen_height}-64'd1)*FB_STRIDE+
 ({48'b0,cfg_screen_width}<<2);
wire [31:0] tex_pixels={16'b0,d[11][15:0]}*{16'b0,d[11][31:16]};
wire [63:0] tex_end={32'b0,d[1]}+({32'b0,tex_pixels}<<2);
wire tex_ok=d[1][1:0]==0 && d[11][15:0]>=1 && d[11][15:0]<=64 &&
 d[11][31:16]>=1 && d[11][31:16]<=64 &&
 ((d[1]>=32'h100000 && tex_end<=64'h800000) ||
  (d[1]>=32'h800000 && tex_end<=64'hd00000)) &&
 !( {32'b0,d[1]}<fb_end && {32'b0,cfg_fb_base}<tex_end );
wire desc_ok=d[0]==4 && d[2]>=cfg_fb_base && d[2][1:0]==0 &&
 d[6]==cfg_stride && d[3]>0 && d[4]>0 &&
 {1'b0,sx}+{1'b0,d[3]}<={17'b0,cfg_screen_width} &&
 {1'b0,sy}+{1'b0,d[4]}<={17'b0,cfg_screen_height} && tex_ok;
wire [31:0] lx=sx>{16'b0,cfg_tile_x}?sx:{16'b0,cfg_tile_x};
wire [31:0] ly=sy>{16'b0,cfg_tile_y}?sy:{16'b0,cfg_tile_y};
wire [31:0] rx=(sx+d[3])<({16'b0,cfg_tile_x}+TILE_W)?
 sx+d[3]:({16'b0,cfg_tile_x}+TILE_W);
wire [31:0] ry=(sy+d[4])<({16'b0,cfg_tile_y}+32'd16)?
 sy+d[4]:({16'b0,cfg_tile_y}+32'd16);
wire hit=lx<rx && ly<ry;
wire [31:0] dx=lx-sx, dy=ly-sy;
// Low32 of integer multiply/add is exactly signed int32 wrapping, even when
// the inputs are interpreted unsigned here. No shift, saturation or UV remap.
wire [31:0] meta_q;
wire [31:0] end_x=sx+d[3]-1'b1, end_y=sy+d[4]-1'b1;
wire [31:0] meta_data={sy[11:4],sx[XSHIFT+7:XSHIFT],end_y[11:4],end_x[XSHIFT+7:XSHIFT]};
generate if(USE_METADATA)begin: metadata
 efx_bram_sdp #(.WIDTH(32),.AW(8),.COLW(16)) boxes(
  .clk(clk),.rclk(clk),.we(state==VALIDATE && count<MAX_SPRITES && desc_ok),
  .we_byte(4'hf),.waddr(count[7:0]),.wdata(meta_data),
  .re(state==META_REQ),.raddr(scan[7:0]),.rdata(meta_q));
end else begin assign meta_q=0;end endgenerate
wire meta_hit=(cfg_tile_x>>XSHIFT)>={4'b0,meta_q[23:16]} &&
 (cfg_tile_x>>XSHIFT)<={4'b0,meta_q[7:0]} &&
 cfg_tile_y[15:4]>={4'b0,meta_q[31:24]} &&
 cfg_tile_y[15:4]<={4'b0,meta_q[15:8]};
wire [31:0] new_u=d[12]+dx[9:0]*d[14]+dy[8:0]*d[16];
wire [31:0] new_v=d[13]+dx[9:0]*d[15]+dy[8:0]*d[17];
task next_sprite;
 begin
  if(scan+1>=count)begin
   if(tile_active)state<=FLUSH;else state<=NEXT_TILE;
  end else begin
   scan<=scan+1'b1; read_addr<=(scan+1'b1)*20;
   word_idx<=0;state<=USE_METADATA?META_REQ:LOAD_REQ;
  end
 end
endtask
integer i;
always @(posedge clk)begin
 if(reset)begin
  state<=IDLE;min_tx<=255;min_ty<=255;max_tx<=0;max_ty<=0;
  batch_done_error<=0;reject_batch<=0;tile_active<=0;
  cfg_fb_base<=0;cfg_stride<=0;cfg_screen_width<=0;cfg_screen_height<=0;
  cfg_tile_x<=0;cfg_tile_y<=0;count<=0;scan<=0;word_idx<=0;
  write_addr<=0;read_addr<=0;last_desc<=0;out_idx<=0;
  issue_count<=0;return_count<=0;return_word<=0;return_addr<=0;
  return_valid<=0;loaded<=0;
  clip_w<=0;clip_h<=0;clip_dst<=0;clip_u<=0;clip_v<=0;
  for(i=0;i<20;i=i+1)d[i]<=0;
 end else begin
 if(PIPE_REPLAY)begin
  return_valid<=pipe_issue;
  if(pipe_start)begin loaded<=0;return_count<=0;end
  if(pipe_issue)begin
   return_word<=issue_word;return_addr<=pipe_addr;
   issue_count<=pipe_start?5'd1:issue_count+1'b1;
  end
  if(return_valid)begin
   d[return_word]<=ram_q[return_addr>>9];
   loaded[return_word]<=1;
   return_count<=return_count+1'b1;
  end
 end
 case(state)
 IDLE:if(batch_valid)begin
  cfg_fb_base<=batch_fb_base;cfg_stride<=batch_stride;
  cfg_screen_width<=batch_screen_width;cfg_screen_height<=batch_screen_height;
  cfg_tile_x<=0;cfg_tile_y<=0;count<=0;word_idx<=0;write_addr<=0;
  min_tx<=255;min_ty<=255;max_tx<=0;max_ty<=0;
  reject_batch<=bad_cfg;batch_done_error<=0;tile_active<=0;state<=RECEIVE;
 end
 RECEIVE:if(in_valid)begin
  d[word_idx]<=in_data;
  if(count>=MAX_SPRITES)reject_batch<=1;
  if(count<MAX_SPRITES)write_addr<=write_addr+1'b1;
  if(in_last && word_idx!=19)begin
   batch_done_error<=1;state<=FINISH;
  end else if(word_idx==19)begin
   last_desc<=in_last;state<=VALIDATE;
  end else word_idx<=word_idx+1'b1;
 end
 VALIDATE:begin
  if(desc_ok)begin
   if(sx[XSHIFT+7:XSHIFT]<min_tx)min_tx<=sx[XSHIFT+7:XSHIFT];
   if(sy[11:4]<min_ty)min_ty<=sy[11:4];
   if(end_x[XSHIFT+7:XSHIFT]>max_tx)max_tx<=end_x[XSHIFT+7:XSHIFT];
   if(end_y[11:4]>max_ty)max_ty<=end_y[11:4];
  end
  if(!desc_ok)reject_batch<=1;
  if(count<MAX_SPRITES)count<=count+1'b1;
  word_idx<=0;
  if(last_desc)begin
   if(reject_batch || !desc_ok || count>=MAX_SPRITES)begin
    batch_done_error<=1;state<=FINISH;
   end else begin
    scan<=0;read_addr<=0;state<=USE_METADATA?META_REQ:LOAD_REQ;
    if(USE_METADATA)begin
     cfg_tile_x<={8'b0,(sx[XSHIFT+7:XSHIFT]<min_tx?sx[XSHIFT+7:XSHIFT]:min_tx)}<<XSHIFT;
     cfg_tile_y<={4'b0,(sy[11:4]<min_ty?sy[11:4]:min_ty),4'b0};
    end
   end
  end else state<=RECEIVE;
 end
 META_REQ:state<=META_GET;
 META_GET:if(meta_hit)state<=LOAD_REQ;else next_sprite;
 LOAD_REQ:state<=LOAD_GET;
 LOAD_GET:if(PIPE_REPLAY)begin
  if(return_valid && return_count==8)state<=CLIP;
 end else begin
  d[word_idx]<=ram_q[read_addr>>9];
  if(word_idx==19)state<=CLIP;
  else begin word_idx<=word_idx+1'b1;read_addr<=read_addr+1'b1;state<=LOAD_REQ;end
 end
 CLIP:if(hit)begin
  clip_w<=rx-lx;clip_h<=ry-ly;
  clip_dst<=d[2]+dy[8:0]*FB_STRIDE+{dx[9:0],2'b0};clip_u<=new_u;clip_v<=new_v;
  out_idx<=0;
  if(tile_active)state<=EMIT;else state<=PRELOAD;
 end else if(!PIPE_REPLAY || return_count==20)next_sprite;
 PRELOAD:if(cmd_ready)state<=PREWAIT;
 PREWAIT:if(target_done_valid)begin
  if(target_done_error)begin batch_done_error<=1;state<=FINISH;end
  else begin tile_active<=1;state<=EMIT;end
 end
 EMIT:if(out_ready && out_valid)begin
  if(out_idx==19)state<=COREWAIT;else out_idx<=out_idx+1'b1;
 end
 COREWAIT:if(core_done_valid)begin
  if(core_done_error)begin batch_done_error<=1;state<=FINISH;end
  else next_sprite;
 end
 FLUSH:if(cmd_ready)state<=FLWAIT;
 FLWAIT:if(target_done_valid)begin
  if(target_done_error)begin batch_done_error<=1;state<=FINISH;end
  else state<=NEXT_TILE;
 end
 NEXT_TILE:begin
  tile_active<=0;scan<=0;read_addr<=0;word_idx<=0;
  if(USE_METADATA ? (cfg_tile_x>>XSHIFT)>=max_tx :
     {1'b0,cfg_tile_x}+TILE_W>={1'b0,cfg_screen_width})begin
   cfg_tile_x<=USE_METADATA?({8'b0,min_tx}<<XSHIFT):16'b0;
   if(USE_METADATA ? cfg_tile_y[11:4]>=max_ty :
      {1'b0,cfg_tile_y}+17'd16>={1'b0,cfg_screen_height})state<=FINISH;
   else begin cfg_tile_y<=cfg_tile_y+16'd16;state<=USE_METADATA?META_REQ:LOAD_REQ;end
  end else begin cfg_tile_x<=cfg_tile_x+TILE_W;state<=USE_METADATA?META_REQ:LOAD_REQ;end
 end
 FINISH:if(batch_done_ready)state<=IDLE;
 default:state<=IDLE;
 endcase
 end
end
endmodule
