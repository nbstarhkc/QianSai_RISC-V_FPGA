`timescale 1ns/1ps
// AXI width bridge: 32-bit narrow side (blit_dma) <-> 128-bit full-width side
// (the SoC DDR master port).
//
// Why this exists: the SoC's 128-bit io_ddrMasters_0 port does not honour narrow
// (SIZE=2) transfers - it advances the address by a full 16 bytes per beat
// regardless of awsize, so 4-byte beats land only on every fourth word. The
// board self-test measured exactly that: copying 24 words left 18 wrong, with
// only indices 0,4,8,12,16,20 (every fourth) correct. The port therefore needs
// full-width SIZE=4 beats, so this bridge packs four consecutive 32-bit engine
// beats into one 128-bit beat on writes and unpacks one 128-bit beat into four
// 32-bit beats on reads. The proven 32-bit engine is left untouched.
//
// Packing is streaming, not buffered: the engine burst address and length are
// known from AW/AR, so the full-width burst is issued immediately and words are
// assembled as beats arrive. A burst starting mid-word simply carries a partial
// strobe on its first word, and likewise on its last.
module axi_bridge_128(
 input wire clk, reset,
 // engine side: 4-byte narrow beats
 input  wire [31:0] e_awaddr,
 input  wire [7:0]  e_awlen,
 input  wire        e_awvalid,
 output wire        e_awready,
 input  wire [31:0] e_wdata,
 input  wire [3:0]  e_wstrb,
 input  wire        e_wlast,
 input  wire        e_wvalid,
 output wire        e_wready,
 output wire [1:0]  e_bresp,
 output wire        e_bvalid,
 input  wire        e_bready,
 input  wire [31:0] e_araddr,
 input  wire [7:0]  e_arlen,
 input  wire        e_arvalid,
 output wire        e_arready,
 output wire [31:0] e_rdata,
 output wire [1:0]  e_rresp,
 output wire        e_rlast,
 output wire        e_rvalid,
 input  wire        e_rready,
 // SoC side: 16-byte full-width beats
 output wire [31:0]  s_awaddr,
 output wire [7:0]   s_awlen,
 output wire [2:0]   s_awsize,
 output wire         s_awvalid,
 input  wire         s_awready,
 output wire [127:0] s_wdata,
 output wire [15:0]  s_wstrb,
 output wire         s_wlast,
 output wire         s_wvalid,
 input  wire         s_wready,
 input  wire [1:0]   s_bresp,
 input  wire         s_bvalid,
 output wire         s_bready,
 output wire [31:0]  s_araddr,
 output wire [7:0]   s_arlen,
 output wire [2:0]   s_arsize,
 output wire         s_arvalid,
 input  wire         s_arready,
 input  wire [127:0] s_rdata,
 input  wire [1:0]   s_rresp,
 input  wire         s_rlast,
 input  wire         s_rvalid,
 output wire         s_rready
);
// number of 16-byte words covering [base, base+4*n): (base&15 + 4n + 15) >> 4
function [9:0] words_for;
 input [31:0] base; input [8:0] nbeats;
 reg [31:0] span;
 begin span = {28'b0,base[3:0]} + {23'b0,nbeats,2'b00}; words_for = (span+32'd15)>>4; end
endfunction

// ------------------------------------------------------------------ write path
// AW is asserted independently of the data FSM: from the moment a burst is
// accepted until the SoC takes the address. Gating AW on a particular data state
// deadlocked one-word bursts (the FSM could move on before AW was accepted, so no
// address was ever issued and the engine waited forever - board FAIL=3).
// Data: gather a whole 16-byte word, then present it. Gather and present never
// overlap, so no handshake can be counted twice.
localparam W_IDLE=0, W_GATHER=1, W_PRESENT=2, W_RESP=3;
reg [1:0]  wst;
reg [31:0] w_base;
reg [31:0] w_beat;              // address of the next engine beat to gather
reg [8:0]  w_nbeats, w_recv, w_groups, w_sent;
reg [127:0] w_acc;
reg [15:0]  w_accs;
reg        w_awdone;
reg [1:0]  w_bresp_r;
reg        w_bpend;             // a B arrived and is waiting for the engine

wire [1:0] w_lane = w_beat[3:2];
// "beats still to gather" and "this beat finishes the word" must be SEPARATE
// conditions. Collapsing them into one "word_full" flag made a one-beat burst look
// full before any beat was taken (recv 0 == nbeats-1), so e_wready stayed low and
// the engine could never deliver its data - the board sat in a blit timeout.
wire w_more_beats = (w_recv < w_nbeats);
wire w_beat_last  = (w_recv == w_nbeats-9'd1);
wire w_word_ends  = (w_lane==2'd3) || w_beat_last;
wire w_all_done   = (w_sent==w_groups-9'd1);
wire w_busy       = (wst!=W_IDLE);

assign s_awaddr = {w_base[31:4],4'b0};
assign s_awlen  = w_groups[7:0] - 8'd1;
assign s_awsize = 3'd4;
assign s_awvalid= w_busy && !w_awdone;          // hold until accepted
assign s_wdata  = w_acc;
assign s_wstrb  = w_accs;
assign s_wlast  = w_all_done;
assign s_wvalid = (wst==W_PRESENT);
assign s_bready = 1'b1;                         // always accept the response
assign e_awready= (wst==W_IDLE);
assign e_wready = (wst==W_GATHER) && w_more_beats;
assign e_bvalid = w_bpend;
assign e_bresp  = w_bresp_r;

always @(posedge clk) begin
 if(reset) begin
  wst<=W_IDLE; w_base<=0; w_beat<=0; w_nbeats<=0; w_recv<=0; w_groups<=0;
  w_sent<=0; w_acc<=0; w_accs<=0; w_awdone<=0; w_bresp_r<=0; w_bpend<=0;
 end else begin
  if(s_awvalid && s_awready) w_awdone<=1;
  // capture the SoC write response and hold it for the engine
  if(s_bvalid && s_bready) begin w_bresp_r<=s_bresp; w_bpend<=1; end
  if(w_bpend && e_bready) w_bpend<=0;

  case(wst)
   W_IDLE: if(e_awvalid) begin
    w_base<=e_awaddr;
    w_beat<=e_awaddr;
    w_nbeats<={1'b0,e_awlen}+9'd1;
    w_groups<=words_for(e_awaddr,{1'b0,e_awlen}+9'd1);
    w_recv<=0; w_sent<=0; w_acc<=0; w_accs<=0; w_awdone<=0;
    wst<=W_GATHER;
   end
   W_GATHER: begin
    if(e_wvalid && e_wready) begin
     w_acc  <= w_acc  | ({96'b0,e_wdata} << {w_lane,5'b0});
     w_accs <= w_accs | ({12'b0,e_wstrb} << {w_lane,2'b0});
     w_beat <= w_beat + 32'd4;
     w_recv <= w_recv + 9'd1;
     if(w_word_ends) wst<=W_PRESENT;
    end
   end
   W_PRESENT: if(s_wready) begin
    w_acc<=0; w_accs<=0;
    w_sent<=w_sent+9'd1;
    wst <= w_all_done ? W_RESP : W_GATHER;
   end
   W_RESP: if(w_awdone) wst<=W_IDLE;            // response handled on the side
   default: wst<=W_IDLE;
  endcase
 end
end

// ------------------------------------------------------------------- read path
// The SoC's DDR controller re-pays full read latency whenever its burst is
// backpressured, so the bridge must NOT gate R acceptance on the engine's
// consumption: doing that inserted a bubble mid-burst and cost ~680 cycles per
// 16-byte word (measured on board: a 32x32 copy took 174083 engine cycles, i.e.
// 170 cycles/pixel against 1.65 for a full clear). A small FIFO decouples the two
// sides: R beats are accepted as fast as they stream, and the engine drains them
// at its own rate. Each FIFO word carries the 16 bytes plus the word index, so a
// burst starting mid-word still delivers the right lane (the leading bytes of the
// first word are simply never requested).
// FIFO depth MUST match the pointer width. rf_wp/rf_rp are 4-bit, so they count
// 0..15; with an 8-deep memory they index 8..15 OUT OF RANGE, which in Verilog is
// undefined - the low bits happen to alias onto the same 8 slots, so it "worked" by
// luck while occupancy stayed <=8, but it is load-dependent and tool-dependent (what
// synthesis does with the dropped high bit is not guaranteed). 16 entries make every
// 4-bit index in range. The extra 128 B of slack is free next to correctness.
localparam RF_DEPTH=16;                // 16 x 16 B = 256 B, pointer width 4 bits
localparam R_IDLE=0, R_ACC=1;
reg r_st;
reg [31:0] r_base;
reg [8:0]  r_nbeats, r_deliv, r_words;
reg [1:0]  r_resp_r;
reg        r_awdone;

reg [127:0] rf_mem [0:RF_DEPTH-1];
reg [3:0]   rf_wp, rf_rp;
reg [4:0]   rf_cnt;
reg [9:0]   rf_win;        // next absolute word index to push
reg [9:0]   rf_head;       // absolute word index currently at the FIFO head
wire [3:0]  rf_next_wp = rf_wp + 4'd1;

wire [31:0] r_off  = {28'b0,r_base[3:0]} + {23'b0,r_deliv,2'b00};
wire [1:0]  r_lane2= r_off[3:2];
wire        r_more = (r_deliv < r_nbeats);
// Offsets include the starting lane: a 256-beat transfer can reach word 64.
// Keep all seven word-index bits (the former [8:4] wrapped at word 32).
// Pop when the delivery completes its word (lane 3), OR when it is the final
// beat of the burst. A burst that ends mid-word never reaches lane 3, and
// without the second term that last word is never popped and the FSM deadlocks.
wire        rf_pop     = (r_st==R_ACC) && r_more && (rf_cnt!=0)
                         && (rf_head=={3'b0,r_off[10:4]}) && e_rready
                         && ((r_off[3:0]==12) || (r_deliv==r_nbeats-9'd1));
wire        rf_push    = s_rvalid && s_rready;

assign s_araddr = {r_base[31:4],4'b0};
assign s_arlen  = r_words[7:0] - 8'd1;
assign s_arsize = 3'd4;
assign s_arvalid= (r_st==R_ACC) && !r_awdone;
assign e_arready= (r_st==R_IDLE);
// accept streaming R beats whenever the FIFO has room and words are still owed
assign s_rready = (r_st==R_ACC) && (rf_cnt != RF_DEPTH) && (rf_win < {1'b0,r_words});
// deliver only when the FIFO head is the word this beat needs (no per-word stall
// is imposed on the SoC side, because acceptance above is not gated on delivery)
assign e_rvalid = (r_st==R_ACC) && r_more && (rf_cnt!=0) && (rf_head=={3'b0,r_off[10:4]});
assign e_rlast  = e_rvalid && (r_deliv==r_nbeats-9'd1);
assign e_rdata  = rf_mem[rf_rp] >> {r_lane2,5'b0};
assign e_rresp  = r_resp_r;

always @(posedge clk) begin
 if(reset) begin
  r_st<=R_IDLE; r_base<=0; r_nbeats<=0; r_deliv<=0; r_words<=0; r_resp_r<=0;
  r_awdone<=0; rf_wp<=0; rf_rp<=0; rf_cnt<=0; rf_win<=0; rf_head<=0;
 end else case(r_st)
  R_IDLE: if(e_arvalid) begin
   r_base<=e_araddr;
   r_nbeats<={1'b0,e_arlen}+9'd1;
   r_words<=words_for(e_araddr,{1'b0,e_arlen}+9'd1);
   r_deliv<=0; r_awdone<=0; rf_wp<=0; rf_rp<=0; rf_cnt<=0; rf_win<=0; rf_head<=0;
   r_st<=R_ACC;
  end
  R_ACC: begin
   if(s_arvalid && s_arready) r_awdone<=1;
   if(rf_push) begin
    rf_mem[rf_wp]<=s_rdata;
    rf_wp<=rf_next_wp;
    rf_win<=rf_win+10'd1;
    if(s_rresp!=0) r_resp_r<=s_rresp;
   end
   if(e_rvalid && e_rready) r_deliv<=r_deliv+9'd1;
   if(rf_pop) begin
    rf_rp<=rf_rp+4'd1;
    rf_head<=rf_head+10'd1;
   end
   rf_cnt <= rf_cnt + (rf_push?5'd1:5'd0) - (rf_pop?5'd1:5'd0);
   if(r_deliv>=r_nbeats && rf_cnt==0) r_st<=R_IDLE;
  end
 endcase
end
endmodule
