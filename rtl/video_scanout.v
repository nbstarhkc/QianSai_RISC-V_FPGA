// 640x480 RGB scanout. Two line banks cross clock domains only after the
// completed-line toggle has synchronized. Present/base uses a held-data mailbox.
module video_scanout(
 input wire clk, reset, ddr_ready,
 input wire pixel_clk, video_locked,
 input wire render_aw_fire,
 input wire [31:0] render_awaddr,
 input wire [7:0] render_awlen,
 input wire [7:0] paddr,
 input wire psel, penable, pwrite,
 input wire [31:0] pwdata,
 output reg [31:0] prdata,
 output wire pslverror,
 output reg [31:0] araddr,
 output wire [7:0] arlen,
 output wire arvalid,
 input wire arready,
 input wire [31:0] rdata,
 input wire [1:0] rresp,
 input wire rlast, rvalid,
 output wire rready,
 output wire [23:0] rgb,
 output reg hs, vs, de
);
// The firmware triple-buffers (FB2@0x480000 holds the frame the loop never waits
// on), so all three bases must be accepted. A base outside the set is rejected;
// the software must also wait for `pending` before ringing the next present, or
// the write is dropped and the scanout repeats the previous frame.
localparam FB0=32'h00100000, FB1=32'h00230000, FB2=32'h00480000;
reg [31:0] next_base;
reg present_toggle;
reg ack_pixel;
(* async_reg = "true" *) reg ack_meta, ack_sync;
reg ack_seen;
reg [31:0] front_base_clk, present_count;
(* async_reg = "true" *) reg present_meta, present_sync;
(* async_reg = "true" *) reg [1:0] reset_pixel_sync;
wire pixel_reset=reset_pixel_sync[1];
always @(posedge pixel_clk or posedge reset or negedge video_locked)
 if(reset || !video_locked) reset_pixel_sync<=3;
 else reset_pixel_sync<={reset_pixel_sync[0],1'b0};
// Retire the mailbox only when its coherent clk-domain front-base snapshot
// updates too. Reading the asynchronous multi-bit pixel front_base on APB is
// unsafe, and exposing pending=0 one cycle before the snapshot is also unsafe.
wire pending=present_toggle!=ack_seen;
wire access=psel && penable;
assign pslverror=access && (paddr[1:0]!=0 || (pwrite && pending) ||
 (pwrite && paddr==8'h08 && pwdata!=FB0 && pwdata!=FB1 && pwdata!=FB2));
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
reg [9:0] x, y;
reg [31:0] scan_fnv, scan_hash_pixel, scan_base_pixel;
reg scan_toggle;
(* async_reg = "true" *) reg scan_meta, scan_sync;
reg scan_seen;
reg [31:0] scan_hash_clk, scan_base_clk, scan_sequence;
reg [31:0] ownership_errors;
wire [32:0] render_end={1'b0,render_awaddr}+({25'b0,render_awlen}+33'd1)*4;
wire touches_front=render_awaddr<front_base_clk+32'd1228800 && render_end>{1'b0,front_base_clk};
wire touches_pending=render_awaddr<next_base+32'd1228800 && render_end>{1'b0,next_base};
always @(posedge clk) begin
 if(reset) ownership_errors<=0;
 else if(render_aw_fire && ((enabled_sync && touches_front) || (pending && touches_pending)))
  ownership_errors<=ownership_errors+1;
end
// Hash the actual RGB stream consumed by the TMDS encoder, not DDR memory.
// The bundled hash/base mailbox remains stable until the next whole frame.
always @(posedge pixel_clk) begin
 if(pixel_reset) begin
  scan_fnv<=32'd2166136261; scan_hash_pixel<=0; scan_base_pixel<=FB0; scan_toggle<=0;
 end else begin
  if(de && enabled) scan_fnv<=(scan_fnv ^ {8'hff,rgb})*32'd16777619;
  if(x==0 && y==480) begin
   scan_hash_pixel<=scan_fnv; scan_base_pixel<=front_base;
   scan_toggle<=~scan_toggle; scan_fnv<=32'd2166136261;
  end
 end
end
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
  8'h10: prdata=front_base_clk;
  8'h14: prdata=ungray(frames_sync);
  8'h18: prdata=ungray(uf_sync);
  8'h1c: prdata=errors;
  8'h20: prdata=lines;
  8'h24: prdata=present_count;
  8'h28: prdata=scan_hash_clk;
  8'h2c: prdata=scan_base_clk;
  8'h30: prdata=scan_sequence;
  8'h34: prdata=32'h56494432; // VID2 coherent front/ack and scan-stream signature
  8'h38: prdata=ownership_errors; // accepted DMA bursts touching protected frame buffers
  default: prdata=0;
 endcase
end
always @(posedge clk) begin
 if(reset) begin
  next_base<=FB0; present_toggle<=0; ack_meta<=0; ack_sync<=0;
  ack_seen<=0; front_base_clk<=FB0; present_count<=0;
  scan_meta<=0; scan_sync<=0; scan_seen<=0; scan_hash_clk<=0; scan_base_clk<=FB0; scan_sequence<=0;
  enabled_meta<=0; enabled_sync<=0; locked_meta<=0; locked_sync<=0;
  frames_meta<=0; frames_sync<=0; uf_meta<=0; uf_sync<=0;
 end else begin
  ack_meta<=ack_pixel; ack_sync<=ack_meta;
  if(ack_sync!=ack_seen) begin
   ack_seen<=ack_sync; front_base_clk<=next_base; present_count<=present_count+1;
  end
  scan_meta<=scan_toggle; scan_sync<=scan_meta;
  if(scan_sync!=scan_seen) begin
   scan_seen<=scan_sync; scan_hash_clk<=scan_hash_pixel;
   scan_base_clk<=scan_base_pixel; scan_sequence<=scan_sequence+1;
  end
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

reg [15:0] epoch;
reg request_toggle;
reg [8:0] request_row;
reg [15:0] request_epoch;
reg [31:0] request_base;
(* async_reg = "true" *) reg request_meta, request_sync;
reg request_seen;
reg complete_toggle, complete_bank, complete_ok;
reg [8:0] complete_row;
reg [15:0] complete_epoch;
(* async_reg = "true" *) reg complete_meta, complete_sync;
reg complete_seen;
reg [8:0] ready_row0, ready_row1;
reg [15:0] ready_epoch0, ready_epoch1;
reg ready0, ready1, line_good, pixel_good;
wire bank_good=y[0] ? (ready1 && ready_row1==y[8:0] && ready_epoch1==epoch) :
                            (ready0 && ready_row0==y[8:0] && ready_epoch0==epoch);
reg [31:0] line_ram[0:2047];
reg [31:0] pixel_data;
always @(posedge pixel_clk) pixel_data<=line_ram[{y[0],x}];
assign rgb=de ? (pixel_good ? pixel_data[23:0] : (enabled ? 24'hff00ff : 24'h000000)) : 24'h000000;
always @(posedge pixel_clk) begin
 if(pixel_reset) begin
  x<=0; y<=480; epoch<=0; front_base<=FB0; enabled<=0;
  present_meta<=0; present_sync<=0; ack_pixel<=0;
  request_toggle<=0; request_row<=0; request_epoch<=0; request_base<=FB0;
  complete_meta<=0; complete_sync<=0; complete_seen<=0;
  ready0<=0; ready1<=0; ready_row0<=0; ready_row1<=0;
  ready_epoch0<=0; ready_epoch1<=0; line_good<=0; pixel_good<=0;
  frames<=0; underflows<=0; hs<=1; vs<=1; de<=0;
 end else begin
  present_meta<=present_toggle; present_sync<=present_meta;
  complete_meta<=complete_toggle; complete_sync<=complete_meta;
  if(complete_sync!=complete_seen) begin
   complete_seen<=complete_sync;
   if(complete_bank) begin ready1<=complete_ok; ready_row1<=complete_row; ready_epoch1<=complete_epoch; end
   else begin ready0<=complete_ok; ready_row0<=complete_row; ready_epoch0<=complete_epoch; end
  end
  hs<=!(x>=656 && x<752); vs<=!(y>=490 && y<492); de<=x<640 && y<480;
  pixel_good<=x==0 ? bank_good : line_good;
  if(x==0 && y<480) begin
   line_good<=bank_good;
   if(enabled && !bank_good) underflows<=underflows+1;
  end
  if(x==0 && y==480) begin
   frames<=frames+1; epoch<=epoch+1;
   if(present_sync!=ack_pixel) begin
    front_base<=next_base; ack_pixel<=present_sync; enabled<=1;
   end
  end
  // Prefetch row 0 one full line before active video; each active line then
  // requests the next row into the bank that is not currently being displayed.
  if(x==0 && enabled && (y==524 || y<479)) begin
   request_row<=y==524 ? 0 : y[8:0]+1'b1;
   request_epoch<=epoch; request_base<=front_base;
   request_toggle<=!request_toggle;
  end
  if(x==799) begin x<=0; y<=y==524 ? 0 : y+1'b1; end
  else x<=x+1'b1;
 end
end

reg [1:0] state;
reg [9:0] word_count;
reg line_error;
reg [8:0] fetching_row;
reg [15:0] fetching_epoch;
// A 2560-byte row in 128-beat (512 B) bursts: five AXI transactions per row
// instead of forty 64-byte ones. Each tiny burst was a separate AR/R round trip
// through the shared read mux, so under DMA traffic the row arrived late and the
// scanout painted its "bad row" colour (24'hff00ff, pink) - measured ~4 pink rows
// per frame via the underflow counter before this change.
assign arlen=127;
assign arvalid=state==1;
assign rready=state==2;
always @(posedge clk) begin
 if(state==2 && rvalid) line_ram[{fetching_row[0],word_count}]<=rdata;
 if(reset) begin
  state<=0; araddr<=0; word_count<=0; line_error<=0;
  request_meta<=0; request_sync<=0; request_seen<=0;
  complete_toggle<=0; complete_bank<=0; complete_row<=0; complete_epoch<=0; complete_ok<=0;
  fetching_row<=0; fetching_epoch<=0; errors<=0; lines<=0;
 end else begin
  request_meta<=request_toggle; request_sync<=request_meta;
  case(state)
   0: if(request_sync!=request_seen && ddr_ready) begin
    request_seen<=request_sync; fetching_row<=request_row; fetching_epoch<=request_epoch;
    araddr<=request_base+{12'b0,request_row,11'b0}+{14'b0,request_row,9'b0};
    word_count<=0; line_error<=0; state<=1;
   end
   1: if(arready) state<=2;
   2: if(rvalid) begin
    word_count<=word_count+1'b1;
    if(rresp!=0 || rlast!=(word_count[6:0]==7'd127)) line_error<=1;
    if(rlast) begin
     if(word_count==639 || word_count[6:0]!=7'd127 || line_error || rresp!=0) begin
      complete_bank<=fetching_row[0]; complete_row<=fetching_row; complete_epoch<=fetching_epoch;
      complete_ok<=word_count==639 && !line_error && rresp==0;
      complete_toggle<=!complete_toggle; state<=0; lines<=lines+1;
      if(word_count!=639 || line_error || rresp!=0) errors<=errors+1;
     end else begin araddr<=araddr+512; state<=1; end
    end
   end
  endcase
 end
end
endmodule
