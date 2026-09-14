`timescale 1ns/1ps
// 1280x720@60 RGB scanout with a 2x integer upscale from a 640x360 framebuffer.
// Two line banks cross clock domains only after the completed-line toggle has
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
module video_scanout(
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
localparam FB0=32'h00100000, FB1=32'h00200000;
// Output (TMDS) timing
localparam H_ACTIVE=1280, H_FP=110, H_SYNC=40, H_TOTAL=1650;
localparam V_ACTIVE=720, V_FP=5, V_SYNC=5, V_TOTAL=750;
// Internal framebuffer: exactly half the output in each axis.
localparam SRC_W=640, SRC_H=360;
localparam BEATS_PER_BURST=16;          // 16 * 16 B = 256 B
localparam BURSTS_PER_ROW=10;           // 10 * 256 B = 2560 B = 640 px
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
 (pwrite && paddr==8'h08 && pwdata!=FB0 && pwdata!=FB1));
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
reg [31:0] errors, lines;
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
reg complete_toggle, complete_bank, complete_ok;
reg [9:0] complete_row;
reg [15:0] complete_epoch;
(* async_reg = "true" *) reg complete_meta, complete_sync;
reg complete_seen;
reg [9:0] ready_row0, ready_row1;
reg [15:0] ready_epoch0, ready_epoch1;
reg ready0, ready1, line_good, pixel_good;
// Source row/column of the output pixel being emitted (the 2x upscale).
wire [9:0] src_row=y[10:1];
wire [9:0] src_col=x[10:1];
wire [7:0] src_beat=src_col[9:2];       // 0..159
reg  [1:0] src_lane;                    // delayed to match line_word's latency
wire bank_good=src_row[0] ? (ready1 && ready_row1==src_row && ready_epoch1==epoch) :
                           (ready0 && ready_row0==src_row && ready_epoch0==epoch);
reg [127:0] line_ram[0:511];            // {bank,beat[7:0]}: 2 banks x 160 beats
reg [127:0] line_word;
wire [31:0] pixel_sel=line_word>>{src_lane,5'b0};
always @(posedge pixel_clk) line_word<=line_ram[{src_row[0],src_beat}];
assign rgb=de ? (pixel_good ? pixel_sel[23:0] : (enabled ? 24'hff00ff : 24'h000000)) : 24'h000000;
always @(posedge pixel_clk) begin
 if(pixel_reset) begin
  x<=0; y<=V_ACTIVE; epoch<=0; front_base<=FB0; enabled<=0;
  present_meta<=0; present_sync<=0; ack_pixel<=0;
  request_toggle<=0; request_row<=0; request_epoch<=0; request_base<=FB0;
  complete_meta<=0; complete_sync<=0; complete_seen<=0;
  ready0<=0; ready1<=0; ready_row0<=0; ready_row1<=0;
  ready_epoch0<=0; ready_epoch1<=0; line_good<=0; pixel_good<=0; src_lane<=0;
  frames<=0; underflows<=0; hs<=1; vs<=1; de<=0;
 end else begin
  // line_word appears one cycle after its address, so the byte lane must be
  // delayed by that same cycle to describe the word actually present.
  src_lane<=src_col[1:0];
  present_meta<=present_toggle; present_sync<=present_meta;
  complete_meta<=complete_toggle; complete_sync<=complete_meta;
  if(complete_sync!=complete_seen) begin
   complete_seen<=complete_sync;
   if(complete_bank) begin ready1<=complete_ok; ready_row1<=complete_row; ready_epoch1<=complete_epoch; end
   else begin ready0<=complete_ok; ready_row0<=complete_row; ready_epoch0<=complete_epoch; end
  end
  // Positive-polarity CEA syncs: the pulse sits after the front porch.
  hs<=(x>=H_ACTIVE+H_FP && x<H_ACTIVE+H_FP+H_SYNC);
  vs<=(y>=V_ACTIVE+V_FP && y<V_ACTIVE+V_FP+V_SYNC);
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
  // One source row serves two output rows, so a new row is needed every even
  // output line. Prefetch it two lines early: rows 1..SRC_H-1 during active
  // video, then row 0 during vblank for the next frame. The row-0 request is
  // deliberately later than the epoch bump at y==V_ACTIVE so it carries the new
  // frame's epoch and matches again at display time.
  if(x==0 && enabled && y[0]==1'b0 && (y<V_ACTIVE-2 || y>V_ACTIVE)) begin
   if(y<V_ACTIVE-2) request_row<=y[10:1]+10'd1;   // 1..SRC_H-1
   else request_row<=10'd0;                       // vblank: row 0, next frame
   request_epoch<=epoch; request_base<=front_base;
   request_toggle<=!request_toggle;
  end
  if(x==H_TOTAL-1) begin x<=0; y<=y==V_TOTAL-1 ? 0 : y+1'b1; end
  else x<=x+1'b1;
 end
end

reg [1:0] state;
reg [3:0] beat_in_burst;
reg [7:0] beat_idx;                     // 0..159 within the row
reg line_error;
reg [9:0] fetching_row;
reg [15:0] fetching_epoch;
assign arlen=8'd15;                    // 16 beats
assign arsize=3'd4;                    // 16 bytes = full port width
assign arvalid=state==1;
assign rready=state==2;
// 64-byte bursts: a source row is 2560 B (10 x 256 B) and every line base is
// 256-byte aligned, so no burst straddles a 4 KiB page.
wire [31:0] row_off = {21'b0,request_row,11'b0} + {23'b0,request_row,9'b0};  // row*2560
always @(posedge clk) begin
 if(state==2 && rvalid) line_ram[{fetching_row[0],beat_idx}]<=rdata;
 if(reset) begin
  state<=0; araddr<=0; beat_in_burst<=0; beat_idx<=0; line_error<=0;
  request_meta<=0; request_sync<=0; request_seen<=0;
  complete_toggle<=0; complete_bank<=0; complete_row<=0; complete_epoch<=0; complete_ok<=0;
  fetching_row<=0; fetching_epoch<=0; errors<=0; lines<=0;
 end else begin
  request_meta<=request_toggle; request_sync<=request_meta;
  case(state)
   0: if(request_sync!=request_seen && ddr_ready) begin
    request_seen<=request_sync; fetching_row<=request_row; fetching_epoch<=request_epoch;
    araddr<=request_base+row_off;
    beat_idx<=0; beat_in_burst<=0; line_error<=0; state<=1;
   end
   1: if(arready) state<=2;
   2: if(rvalid) begin
    if(rresp!=0 || rlast!=(beat_in_burst==4'd15)) line_error<=1;
    if(beat_in_burst==4'd15) begin
     beat_in_burst<=4'd0; beat_idx<=beat_idx+8'd1;
     if(beat_idx==(BEATS_PER_BURST*BURSTS_PER_ROW-1)) begin
      complete_bank<=fetching_row[0]; complete_row<=fetching_row; complete_epoch<=fetching_epoch;
      complete_ok<=!line_error && rresp==0;
      complete_toggle<=!complete_toggle; state<=0; lines<=lines+1;
      if(line_error || rresp!=0) errors<=errors+1;
     end else begin
      araddr<=araddr+32'd256; state<=1;
     end
    end else begin beat_in_burst<=beat_in_burst+4'd1; beat_idx<=beat_idx+8'd1; end
   end
  endcase
 end
end
endmodule
