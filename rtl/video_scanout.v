`timescale 1ns/1ps
`include "rtl/efx_bram_sdp.v"
// 1280x720@60 RGB scanout with a 2x integer upscale from a 640x360 framebuffer.
// Prefetched line banks cross clock domains only after the completed-line toggle has
// synchronized. Present/base uses a held-data mailbox.
//
// Why 720p60 rather than 1080p60: the TMDS serial link runs at 10x the pixel
// clock, so 1080p60 needs 1485 Mbps against the Ti60F225 (I3) half-rate LVDS
// ceiling of 1500 Mbps - 99% of the limit, with no margin for temperature or
// board skew. 720p60 needs only 742.5 Mbps, exactly what the official HDMI
// reference design runs at, and is therefore the highest mode this board can be
// trusted at. The panel still receives a standard 1280x720@60 signal.
//
// The framebuffer is half the output in each axis and the scanout doubles every
// source pixel (twice horizontally, twice vertically, selected on x[0]/y[0]).
// Integer scaling is the correct way to present pixel art: each source pixel
// becomes a crisp 2x2 block rather than a blurred resample.
//
// CEA-861 720p60 timing, both syncs positive:
//   H: 1280 active, 110 front, 40 sync, 220 back -> 1650
//   V:  720 active,   5 front,  5 sync,  20 back ->  750
//   pixel clock 74.25 MHz -> exactly 60.000 Hz, TMDS 742.5 Mbps
module video_scanout #(
 parameter LINE_BANKS=4,
 /* Default = the existing 1280x720 path (640x360 source, 2x).  The
    640x480 mode passes SRC_H=480, SCALE=1 and the VGA timing below. */
 parameter SRC_W=640,
 parameter SRC_H=360,
 parameter SCALE=2,
 parameter H_FP=110,
 parameter H_SYNC=40,
 parameter H_TOTAL=1650,
 parameter V_FP=5,
 parameter V_SYNC=5,
 parameter V_TOTAL=750,
 parameter NEG_SYNC=0,
 parameter FB0_BASE=32'h00100000,
 parameter FB1_BASE=32'h00200000,
 parameter FB2_BASE=32'h00400000,
 parameter NUM_BUFFERS=3,
 /* Per-row read granularity. 80x2 keeps every burst <=1280 B; 160x1 issues
    one 2560 B AR per row (fewer requests, longer bursts). */
 parameter BEATS_PER_BURST=80,
 parameter BURSTS_PER_ROW=2
)(
 input wire clk, reset, ddr_ready,
 input wire pixel_clk, video_locked,
 input wire [7:0] paddr,
 input wire psel, penable, pwrite,
 input wire [31:0] pwdata,
 output reg [31:0] prdata,
 output wire pslverror,
 output reg [31:0] araddr,
 output wire [7:0] arlen,
 output wire [2:0] arsize,
 output wire arvalid,
 input wire arready,
 input wire [127:0] rdata,
 input wire [1:0] rresp,
 input wire rlast, rvalid,
 output wire rready,
 output wire [23:0] rgb,
 output reg hs, vs, de
);
localparam FB0=FB0_BASE, FB1=FB1_BASE, FB2=FB2_BASE;
// Output raster: active area is derived from the source and integer scale.
localparam H_ACTIVE=SRC_W*SCALE;
localparam V_ACTIVE=SRC_H*SCALE;
localparam BANK_BITS=$clog2(LINE_BANKS), LOOKAHEAD=LINE_BANKS-1;
localparam BURST_BYTES=BEATS_PER_BURST*16;
reg [31:0] next_base;
reg present_toggle;
reg ack_pixel;
(* async_reg = "true" *) reg ack_meta, ack_sync;
(* async_reg = "true" *) reg present_meta, present_sync;
(* async_reg = "true" *) reg [1:0] reset_pixel_sync;
wire pixel_reset=reset_pixel_sync[1];
always @(posedge pixel_clk or posedge reset or negedge video_locked)
 if(reset || !video_locked) reset_pixel_sync<=3;
 else reset_pixel_sync<={reset_pixel_sync[0],1'b0};
wire pending=present_toggle!=ack_sync;
wire access=psel && penable;
assign pslverror=access && (paddr[1:0]!=0 || (pwrite && pending) ||
 (pwrite && paddr==8'h08 && pwdata!=FB0 && pwdata!=FB1 &&
  !(NUM_BUFFERS==3 && pwdata==FB2)));
reg [31:0] front_base;
reg enabled;
(* async_reg = "true" *) reg enabled_meta, enabled_sync;
(* async_reg = "true" *) reg locked_meta, locked_sync;
reg [31:0] frames, underflows;
reg [31:0] frames_gray, underflows_gray;
always @(posedge pixel_clk) begin
 if(pixel_reset) begin frames_gray<=0; underflows_gray<=0; end
 else begin frames_gray<=frames^(frames>>1); underflows_gray<=underflows^(underflows>>1); end
end
(* async_reg = "true" *) reg [31:0] frames_meta, frames_sync, uf_meta, uf_sync;
reg [31:0] errors, lines, max_fetch_cycles;
function [31:0] ungray;
 input [31:0] x;
 integer k;
 begin ungray[31]=x[31]; for(k=30;k>=0;k=k-1) ungray[k]=ungray[k+1]^x[k]; end
endfunction
always @* begin
 case(paddr)
  8'h00: prdata=32'h56494431;
  8'h04: prdata={29'b0,locked_sync,pending,enabled_sync};
  8'h08: prdata=next_base;
  8'h10: prdata=front_base;
  8'h14: prdata=ungray(frames_sync);
  8'h18: prdata=ungray(uf_sync);
  8'h1c: prdata=errors;
  8'h20: prdata=lines;
  8'h24: prdata=NUM_BUFFERS==3 ? 32'h42554633 : 32'h00000000; // BUF3
  8'h28: prdata=max_fetch_cycles; // request arrival to completed line, core cycles
  8'h2c: prdata=LINE_BANKS;
  default: prdata=0;
 endcase
end
always @(posedge clk) begin
 if(reset) begin
  next_base<=FB0; present_toggle<=0; ack_meta<=0; ack_sync<=0;
  enabled_meta<=0; enabled_sync<=0; locked_meta<=0; locked_sync<=0;
  frames_meta<=0; frames_sync<=0; uf_meta<=0; uf_sync<=0;
 end else begin
  ack_meta<=ack_pixel; ack_sync<=ack_meta;
  enabled_meta<=enabled; enabled_sync<=enabled_meta;
  locked_meta<=video_locked; locked_sync<=locked_meta;
  frames_meta<=frames_gray; frames_sync<=frames_meta;
  uf_meta<=underflows_gray; uf_sync<=uf_meta;
  if(access && pwrite && !pslverror) begin
   if(paddr==8'h08) next_base<=pwdata;
   if(paddr==8'h0c && pwdata[0]) present_toggle<=!present_toggle;
  end
 end
end

// Output raster counters: x spans H_TOTAL, y spans V_TOTAL.
reg [11:0] x;
reg [10:0] y;
reg [15:0] epoch;
reg request_toggle;
reg [9:0] request_row;
reg [15:0] request_epoch;
reg [31:0] request_base;
(* async_reg = "true" *) reg request_meta, request_sync;
reg request_seen;
reg complete_toggle, complete_ok;
reg [BANK_BITS-1:0] complete_bank;
reg [9:0] complete_row;
reg [15:0] complete_epoch;
(* async_reg = "true" *) reg complete_meta, complete_sync;
reg complete_seen;
reg [9:0] ready_row[0:LINE_BANKS-1];
reg [15:0] ready_epoch[0:LINE_BANKS-1];
reg [LINE_BANKS-1:0] ready;
reg line_good, pixel_good;
integer bank;
// Source row/column of the output pixel being emitted.  SCALE=2 is the old
// 720p path; SCALE=1 drives 640x480 directly.
wire [9:0] src_row = (SCALE==1) ? y[9:0] : y[10:1];
wire [9:0] src_col = (SCALE==1) ? x[9:0] : x[10:1];
wire [7:0] src_beat=src_col[9:2];       // 0..159
reg  [1:0] src_lane;                    // delayed to match line_word's latency
wire [BANK_BITS-1:0] src_bank=src_row[BANK_BITS-1:0];
wire bank_good=ready[src_bank] && ready_row[src_bank]==src_row && ready_epoch[src_bank]==epoch;
// HDMI needs only RGB. Split each 160-beat row into 128+32 so block RAM does
// not reserve 256 beats per row; both read ports retain one-cycle latency.
// Official efx_bram SDP with dual clocks (write on core clk, read on pixel_clk).
// line_main 1024x96 -> 10 x 1024x10; line_tail 256x96 -> 5 x 512x20.
wire [95:0] main_word_r,tail_word_r;
wire [95:0] main_word=main_word_r, tail_word=tail_word_r;
reg src_tail;
wire [95:0] line_word=src_tail ? tail_word : main_word;
wire [23:0] pixel_sel=src_lane==0 ? line_word[23:0] :
                       src_lane==1 ? line_word[47:24] :
                       src_lane==2 ? line_word[71:48] : line_word[95:72];
always @(posedge pixel_clk) src_tail<=src_beat[7];
// Write side (core clk) is bound after the fetch FSM signals are declared.
assign rgb=de ? (pixel_good ? pixel_sel : (enabled ? 24'hff00ff : 24'h000000)) : 24'h000000;
always @(posedge pixel_clk) begin
 if(pixel_reset) begin
  x<=0; y<=V_ACTIVE; epoch<=0; front_base<=FB0; enabled<=0;
  present_meta<=0; present_sync<=0; ack_pixel<=0;
  request_toggle<=0; request_row<=0; request_epoch<=0; request_base<=FB0;
  complete_meta<=0; complete_sync<=0; complete_seen<=0;
  ready<=0;
  for(bank=0;bank<LINE_BANKS;bank=bank+1)begin ready_row[bank]<=0;ready_epoch[bank]<=0;end
  line_good<=0; pixel_good<=0; src_lane<=0;
  frames<=0; underflows<=0; hs<=1; vs<=1; de<=0;
 end else begin
  // line_word appears one cycle after its address, so the byte lane must be
  // delayed by that same cycle to describe the word actually present.
  src_lane<=src_col[1:0];
  present_meta<=present_toggle; present_sync<=present_meta;
  complete_meta<=complete_toggle; complete_sync<=complete_meta;
  if(complete_sync!=complete_seen) begin
   complete_seen<=complete_sync;
   ready[complete_bank]<=complete_ok; ready_row[complete_bank]<=complete_row; ready_epoch[complete_bank]<=complete_epoch;
  end
  // Sync pulse sits after the front porch.  720p uses positive polarity;
  // 640x480 keeps the standard VGA negative polarity.
  hs<=NEG_SYNC ? !(x>=H_ACTIVE+H_FP && x<H_ACTIVE+H_FP+H_SYNC)
                :  (x>=H_ACTIVE+H_FP && x<H_ACTIVE+H_FP+H_SYNC);
  vs<=NEG_SYNC ? !(y>=V_ACTIVE+V_FP && y<V_ACTIVE+V_FP+V_SYNC)
                :  (y>=V_ACTIVE+V_FP && y<V_ACTIVE+V_FP+V_SYNC);
  de<=(x<H_ACTIVE && y<V_ACTIVE);
  pixel_good<=x==0 ? bank_good : line_good;
  if(x==0 && y<V_ACTIVE) begin
   line_good<=bank_good;
   if(enabled && !bank_good) underflows<=underflows+1;
  end
  if(x==0 && y==V_ACTIVE) begin
   frames<=frames+1; epoch<=epoch+1;
   if(present_sync!=ack_pixel) begin
    front_base<=next_base; ack_pixel<=present_sync; enabled<=1;
   end
  end
  // Prime LOOKAHEAD rows after the VBlank flip, then request one new source
  // row per output row (SCALE=1) or every two output rows (SCALE=2).
  if(x==0 && enabled && ((SCALE==1) || (y[0]==1'b0)) &&
     (y<V_ACTIVE-SCALE*LOOKAHEAD ||
      (y>=V_ACTIVE+SCALE && y<=V_ACTIVE+SCALE*LOOKAHEAD))) begin
   if(y<V_ACTIVE) request_row<=y/SCALE+LOOKAHEAD;
   else request_row<=(y-V_ACTIVE-SCALE)/SCALE;
   request_epoch<=epoch; request_base<=front_base;
   request_toggle<=!request_toggle;
  end
  if(x==H_TOTAL-1) begin x<=0; y<=y==V_TOTAL-1 ? 0 : y+1'b1; end
  else x<=x+1'b1;
 end
end

reg [1:0] state;
reg [7:0] beat_in_burst;
reg [7:0] beat_idx;                     // 0..159 within the row
reg line_error;
reg [9:0] fetching_row;
reg [15:0] fetching_epoch;
assign arlen=BEATS_PER_BURST-1;
assign arsize=3'd4;                    // 16 bytes = full port width
assign arvalid=state==1;
assign rready=state==2;
// 512-byte bursts: every 2560-byte row is 512-byte aligned, so no burst
// straddles a 4 KiB page. The scan client still has priority at burst boundaries.
// Capture every synchronized request even while a previous line is waiting
// for DDR. A single toggle checked only when idle can silently lose requests.
reg [31:0] req_base[0:3],req_stamp[0:3];
reg [9:0] req_row[0:3];
reg [15:0] req_epoch[0:3];
reg [1:0] req_head,req_tail;
reg [2:0] req_count;
reg [31:0] core_cycles,fetch_stamp;
wire line_wr = (state==2) && rvalid;
wire [95:0] line_wdata = {rdata[119:96],rdata[87:64],rdata[55:32],rdata[23:0]};
efx_bram_sdp #(.WIDTH(96),.AW(10),.COLW(10),.WRITE_MODE("READ_UNKNOWN")) u_line_main(
 .clk(clk),.rclk(pixel_clk),
 .we(line_wr && !beat_idx[7]),.we_byte(12'hfff),
 .waddr({fetching_row[BANK_BITS-1:0],beat_idx[6:0]}),.wdata(line_wdata),
 .re(1'b1),.raddr({src_bank,src_beat[6:0]}),.rdata(main_word_r)
);
efx_bram_sdp #(.WIDTH(96),.AW(8),.COLW(20),.WRITE_MODE("READ_UNKNOWN")) u_line_tail(
 .clk(clk),.rclk(pixel_clk),
 .we(line_wr && beat_idx[7]),.we_byte(12'hfff),
 .waddr({fetching_row[BANK_BITS-1:0],beat_idx[4:0]}),.wdata(line_wdata),
 .re(1'b1),.raddr({src_bank,src_beat[4:0]}),.rdata(tail_word_r)
);
// synthesis translate_off
// TB probe (tb_mux): 128-bit view of each beat, alpha forced 0. Not synthesised.
reg [127:0] line_ram [0:LINE_BANKS*256-1];
always @(posedge clk) if(line_wr)
 line_ram[{fetching_row[BANK_BITS-1:0], beat_idx}] <=
  {8'h00, line_wdata[95:72], 8'h00, line_wdata[71:48],
   8'h00, line_wdata[47:24], 8'h00, line_wdata[23:0]};
// synthesis translate_on
wire req_pop=state==0 && req_count!=0 && ddr_ready;
wire req_arrived=request_sync!=request_seen;
wire req_push=req_arrived && (req_count<4 || req_pop);
wire req_overflow=req_arrived && !req_push;
wire [9:0] next_row=req_row[req_head];
wire [31:0] row_off={21'b0,next_row,11'b0}+{23'b0,next_row,9'b0};
wire line_done=state==2 && rvalid && beat_idx==(BEATS_PER_BURST*BURSTS_PER_ROW-1) && beat_in_burst==(BEATS_PER_BURST-1);
wire finish_error=line_done && (line_error || rresp!=0 || !rlast);
always @(posedge clk) begin
 if(reset) begin
  state<=0; araddr<=0; beat_in_burst<=0; beat_idx<=0; line_error<=0;
  request_meta<=0; request_sync<=0; request_seen<=0;
  complete_toggle<=0; complete_bank<=0; complete_row<=0; complete_epoch<=0; complete_ok<=0;
  fetching_row<=0; fetching_epoch<=0; errors<=0; lines<=0;
  req_head<=0;req_tail<=0;req_count<=0;core_cycles<=0;fetch_stamp<=0;max_fetch_cycles<=0;
 end else begin
  request_meta<=request_toggle; request_sync<=request_meta;
  core_cycles<=core_cycles+1;
  if(req_arrived)request_seen<=request_sync;
  if(req_push)begin
   req_base[req_tail]<=request_base;req_row[req_tail]<=request_row;
   req_epoch[req_tail]<=request_epoch;req_stamp[req_tail]<=core_cycles;req_tail<=req_tail+1'b1;
  end
  if(req_pop)req_head<=req_head+1'b1;
  case({req_push,req_pop})
   2'b10:req_count<=req_count+1'b1;
   2'b01:req_count<=req_count-1'b1;
   default:;
  endcase
  if(req_overflow || finish_error)errors<=errors+{31'b0,req_overflow}+{31'b0,finish_error};
  if(line_done && core_cycles-fetch_stamp>max_fetch_cycles)max_fetch_cycles<=core_cycles-fetch_stamp;
  case(state)
   0: if(req_pop) begin
    fetching_row<=next_row; fetching_epoch<=req_epoch[req_head];fetch_stamp<=req_stamp[req_head];
    araddr<=req_base[req_head]+row_off;
    beat_idx<=0; beat_in_burst<=0; line_error<=0; state<=1;
   end
   1: if(arready) state<=2;
   2: if(rvalid) begin
    if(rresp!=0 || rlast!=(beat_in_burst==(BEATS_PER_BURST-1))) line_error<=1;
    if(beat_in_burst==(BEATS_PER_BURST-1)) begin
     beat_in_burst<=8'd0; beat_idx<=beat_idx+8'd1;
     if(beat_idx==(BEATS_PER_BURST*BURSTS_PER_ROW-1)) begin
      complete_bank<=fetching_row[BANK_BITS-1:0]; complete_row<=fetching_row; complete_epoch<=fetching_epoch;
      complete_ok<=!line_error && rresp==0 && rlast;
      complete_toggle<=!complete_toggle; state<=0; lines<=lines+1;
     end else begin
      araddr<=araddr+BURST_BYTES; state<=1;
     end
    end else begin beat_in_burst<=beat_in_burst+8'd1; beat_idx<=beat_idx+8'd1; end
   end
  endcase
 end
end
endmodule
