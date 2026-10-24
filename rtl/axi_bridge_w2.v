`include "efx_bram_sdp.v"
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
// Reads unpack buffered wide beats. Writes collect a complete burst on-chip
// before claiming the DDR port, then stream at 128 bits/cycle when ready.
// A private optional fill descriptor generates repeated colors directly.
// Partial first/last words retain exact byte strobes.
module axi_bridge_w2 #(parameter FAST_FILL=0)(
 input wire clk, reset,
 input wire e_fill,
 input wire [31:0] e_fill_color,
 // engine side: 4-byte pixels; W accepts 1 or 2 pixels per beat
// 2px/拍读已落地（e_rdata[63:0]，跨行界退化单字拍），与写侧对称。
 // e_wstrb[7:4]==0 → legacy 1 pixel in e_wdata[31:0]; else 2 pixels.
 input  wire [31:0] e_awaddr,
 input  wire [7:0]  e_awlen,
 input  wire        e_awvalid,
 output wire        e_awready,
 input  wire [63:0] e_wdata,
 input  wire [7:0]  e_wstrb,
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
 output wire [63:0] e_rdata,   // 2px/拍：{第 i+1 字, 第 i 字}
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
// After packing (or accepting a fill descriptor), AW remains asserted until
// accepted, independently of W progress. This also covers one-word bursts.
// Collect a complete narrow burst before taking the shared DDR write port.
// The controller can serve scanout/background reads while pixels are gathered;
// once AW is issued, 128-bit data streams without narrow-side packing gaps.
localparam W_IDLE=0,W_GATHER=1,W_SEND=2,W_RESP=3;
reg [1:0] wst;
reg [31:0] w_base,w_beat;
reg [8:0] w_nbeats,w_recv,w_groups;
reg [127:0] w_acc;
reg [15:0] w_accs;
// At most 65 words cover an unaligned 256-beat request. No entry needs reset:
// the entire burst is gathered before W_SEND can read it.
// Official efx_bram SDP, 8 x EFX_RAM10 512x20 columns (144 bits).
reg [6:0] w_store_index,w_read_index;
wire [143:0] w_payload;
reg w_awdone,w_out_valid,w_out_last,w_fill;
reg w_spill_flush;
reg [31:0] w_fill_color;
reg [15:0] w_first_mask,w_last_mask,w_fill_mask;
wire [11:0] fill_end={8'b0,e_awaddr[3:0]}+({4'b0,e_awlen}+12'd1)*4;
/* B responses are accepted into a 4-entry queue instead of being held until
   the engine consumes them.  The DDR write channel can then retire a burst
   while the engine is still issuing the next block, which shortens the
   per-burst write-response gap that shows up as p1b. */
reg [1:0] bq_resp[0:3];
reg [1:0] bq_head,bq_tail;
reg [2:0] bq_count;
wire [1:0] w_lane=w_beat[3:2];
wire w_more_beats=w_recv<w_nbeats;
wire w_beat_last=w_recv==w_nbeats-9'd1;
wire w_take=e_wvalid&&e_wready;
// e_wstrb[7:4]!=0 marks a 2px beat. High nibble 4'h8 is the pair tag with
// pixel1 write-suppressed (key hit); real pixel1 enables then read as 0.
wire [3:0] p1_be = (e_wstrb[7:4]==4'h8) ? 4'h0 : e_wstrb[7:4];
wire w_pair=w_take && (e_wstrb[7:4]!=4'b0) && ((w_recv+9'd1)<w_nbeats);
wire w_cross=w_pair && (w_lane==2'd3); // second pixel spills into next 16B word
wire [1:0] w_lane2=w_lane+2'd1;
wire w_beat_last2=w_pair ? ((w_recv+9'd2)>=w_nbeats) : w_beat_last;
wire w_word_ends= w_cross ? 1'b1 :
                 (w_lane==3) || w_beat_last2 || (w_pair && w_lane==2'd2);
wire w_fetch=wst==W_SEND&&(!w_out_valid||s_wready)&&{2'b0,w_read_index}<w_groups;
wire [127:0] w_px0=w_acc|({96'b0,e_wdata[31:0]}<<{w_lane,5'b0});
wire [15:0]  w_st0=w_accs|({12'b0,e_wstrb[3:0]}<<{w_lane,2'b0});
wire [127:0] w_packed= w_cross ? w_px0 :
  (w_pair ? (w_px0|({96'b0,e_wdata[63:32]}<<{w_lane2,5'b0})) : w_px0);
wire [15:0] w_packed_strb= w_cross ? w_st0 :
  (w_pair ? (w_st0|({12'b0,p1_be}<<{w_lane2,2'b0})) : w_st0);
wire [127:0] w_hi={96'b0,e_wdata[63:32]}<<{w_lane2,5'b0};
wire [15:0]  w_his={12'b0,p1_be}<<{w_lane2,2'b0};
wire [127:0] write_words_data;
wire w_words_re = w_fetch && !w_fill;
// Strobe is 16 bits x 65 -- keep it in FFs so the RAM is 7x20b (was 8).
// Flat FF: an unpacked [0:64] array re-infers as one M9K.
reg [1039:0] w_strb_flat;
reg [15:0] w_strb_q;
wire w_store_we = (w_take && w_word_ends) || w_spill_flush;
wire [127:0] w_store_data = w_spill_flush ? w_acc : (w_cross ? w_px0 : w_packed);
wire [15:0]  w_store_strb = w_spill_flush ? w_accs : (w_cross ? w_st0 : w_packed_strb);
efx_bram_sdp #(.WIDTH(128),.AW(7),.COLW(20)) u_write_words(
 .clk(clk),.rclk(clk),
 .we(w_store_we),.we_byte(16'hffff),
 .waddr(w_store_index[6:0]),.wdata(w_store_data),
 .re(w_words_re),.raddr(w_read_index[6:0]),.rdata(write_words_data)
);
always @(posedge clk) begin
  if(w_store_we) w_strb_flat[w_store_index[6:0]*16 +: 16] <= w_store_strb;
  if(w_words_re) w_strb_q <= w_strb_flat[w_read_index[6:0]*16 +: 16];
end
assign w_payload = {w_strb_q, write_words_data};
assign s_awaddr={w_base[31:4],4'b0};
assign s_awlen=w_groups[7:0]-8'd1;
assign s_awsize=3'd4;
assign s_awvalid=(wst==W_SEND||wst==W_RESP)&&!w_awdone;
assign s_wdata=w_fill?{4{w_fill_color}}:w_payload[127:0];
assign s_wstrb=w_fill?w_fill_mask:w_payload[143:128];
assign s_wlast=w_out_last;
assign s_wvalid=w_out_valid;
assign s_bready=bq_count<3'd4;
assign e_awready=wst==W_IDLE;
assign e_wready=wst==W_GATHER&&w_more_beats;
assign e_bvalid=bq_count!=3'd0;
assign e_bresp=bq_resp[bq_head];
always @(posedge clk)begin
 if(reset)begin
  wst<=W_IDLE;w_base<=0;w_beat<=0;w_nbeats<=0;w_recv<=0;w_groups<=0;
  w_acc<=0;w_accs<=0;w_store_index<=0;w_read_index<=0;w_out_valid<=0;w_out_last<=0;
  w_awdone<=0;bq_head<=0;bq_tail<=0;bq_count<=0;w_fill<=0;w_fill_color<=0;w_first_mask<=0;w_last_mask<=0;w_fill_mask<=0;
  w_spill_flush<=0;
 end else begin
  if(s_awvalid&&s_awready)w_awdone<=1;
  if(s_bvalid&&s_bready)bq_resp[bq_tail]<=s_bresp;
  if(s_bvalid&&s_bready)bq_tail<=bq_tail+2'd1;
  if(e_bvalid&&e_bready)bq_head<=bq_head+2'd1;
  case({s_bvalid&&s_bready,e_bvalid&&e_bready})
   2'b10:bq_count<=bq_count+3'd1;
   2'b01:bq_count<=bq_count-3'd1;
   default:;
  endcase
  if(s_wvalid&&s_wready)w_out_valid<=0;
  if(w_fetch)begin
   w_fill_mask<=(w_read_index==0?w_first_mask:16'hffff)&
                (({2'b0,w_read_index}==w_groups-1'b1) ? w_last_mask : 16'hffff);
   w_out_valid<=1;w_out_last<=({2'b0,w_read_index}==w_groups-1'b1);w_read_index<=w_read_index+1'b1;
  end
  case(wst)
   W_IDLE:if(e_awvalid)begin
    w_base<=e_awaddr;w_beat<=e_awaddr;
    w_nbeats<={1'b0,e_awlen}+9'd1;
    w_groups<=words_for(e_awaddr,{1'b0,e_awlen}+9'd1);
    w_recv<=0;w_acc<=0;w_accs<=0;w_awdone<=0;w_store_index<=0;w_read_index<=0;w_spill_flush<=0;
    w_fill<=FAST_FILL&&e_fill;w_fill_color<=e_fill_color;
    w_first_mask<=16'hffff<<e_awaddr[3:0];
    w_last_mask<=fill_end[3:0]==0?16'hffff:16'hffff>>(16-fill_end[3:0]);
    wst<=(FAST_FILL&&e_fill)?W_SEND:W_GATHER;
   end
   W_GATHER:if(w_spill_flush)begin
    // Flush the spilled pixel of a final pair that crossed a 16B word.
    // One write port: the crossing word was stored last cycle; this stores w_hi.
    w_store_index<=w_store_index+1'b1;
    w_acc<=0;w_accs<=0;w_spill_flush<=0;wst<=W_SEND;
   end else if(w_take)begin
    w_beat<=w_beat+(w_pair?32'd8:32'd4);
    w_recv<=w_pair?(w_recv+9'd2):(w_recv+9'd1);
    if(w_cross)begin
     w_store_index<=w_store_index+1'b1;
     w_acc<=w_hi;w_accs<=w_his;
     if(w_beat_last2)begin
      // Last pair spilled into the next word: flush w_hi next cycle.
      w_spill_flush<=1'b1;
     end
    end else if(w_word_ends)begin
     w_acc<=0;w_accs<=0;w_store_index<=w_store_index+1'b1;
     if(w_beat_last2)wst<=W_SEND;
    end else begin w_acc<=w_packed;w_accs<=w_packed_strb;end
   end
   W_SEND:if(s_wvalid&&s_wready&&s_wlast)wst<=W_RESP;
   W_RESP:if(w_awdone&&!w_out_valid)wst<=W_IDLE;
   default:wst<=W_IDLE;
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
// FIFO depth MUST match the pointer width (rf_wp/rf_rp count 0..RF_DEPTH-1):
// a deeper memory than the pointer can address is fine, but pointers indexing
// OUT OF RANGE is undefined in Verilog - the low bits happen to alias, so it
// "works" by luck while occupancy stays small, but it is load- and tool-dependent.
// NCTX=8 uses 3-bit pointers with RF_DEPTH=8: every index in range.
// ------------------------------------------------------------------ read path
// Two narrow read contexts may be in flight at once (NCTX=2). Each owns a wide
// reorder ring; the engine-facing stream is still delivered strictly in issue
// order, but the second context's full-width AR - and its returning words - can
// overlap the first context's delivery, hiding short-burst DDR latency. The DDR
// returns same-ID bursts in issue order, so both upstream issue and upstream
// receive walk the contexts in FIFO order. With one engine request at a time
// this collapses to the original single-context behaviour.
localparam RF_DEPTH=8;                 // 8 x 16 B = 128 B per context（rf_mem 64 行 = 8 窗 x 8 行）
localparam NCTX=6;   /* 六在途窄读（4→6）：实测 body 窗 rwait≈3ms/帧是 e_accept=qn<NCTX
                      * 的 AR 墙（p05 系）。6 窗 x 8 行共享同一 64x128 rf_mem（无新 BRAM，
                      * 地址 {ctx[2:0],ptr[2:0]}，ctx 6/7 不用）。NCTX=8 实测 +1039 XLR
                      * 溢出容量（61068/60800），6 = +~520 XLR 确定性入容量。
                      * 窗深 8 行能整收实测 bg 行读 burst（≈10 宽字，滑窗本就支持更长）。
                      * 指针宽=窗深不变量：3 位指针对 8 行环，所有索引在界内。
                      * qh/qt 是 mod-NCTX 环：非 2 幂须显式回绕（qh==NCTX-1 → 0）。 */
integer rc;
reg [31:0] r_base [0:NCTX-1];
reg [8:0]  r_nb   [0:NCTX-1];          // narrow beats owed to engine
reg [8:0]  r_dl   [0:NCTX-1];          // narrow beats delivered
reg        r_occ  [0:NCTX-1];          // context occupied
reg        r_aw   [0:NCTX-1];          // wide AR accepted upstream
reg        r_rr   [0:NCTX-1];          // all wide words received (RLAST)
reg [1:0]  r_rsp  [0:NCTX-1];          // latched RRESP per context
// Official efx_bram SDP, 7 x EFX_RAM10 512x20 columns (128 bits).
reg [2:0]  rf_wp [0:NCTX-1], rf_rp [0:NCTX-1];
reg [3:0]  rf_cnt[0:NCTX-1];
reg [9:0]  rf_win[0:NCTX-1];           /* 已收宽字数；已弹数=rw-rf_cnt（rf_head 派生） */
reg [2:0]  qh, qt;                     // delivery head / alloc tail
reg [3:0]  qn;                        // occupied contexts 0..NCTX

// accept a new engine read whenever a context slot is free; never allocate in the
// same cycle the head retires (avoids enqueue/dequeue colliding on the 2-slot FIFO)
wire       head_done = r_occ[qh] && (r_dl[qh]>=r_nb[qh]) && (rf_cnt[qh]==0) && r_rr[qh];
wire       e_accept = (qn<NCTX) && !head_done;
assign     e_arready= e_accept;

// FIFO order: qh is the oldest occupied context. When TWO contexts are occupied
// the second one is qh^1. qt is the next FREE allocation slot and aliases back to
// qh once the FIFO is full (qn==2), so it must never select the second in-flight
// context - using it there left the second wide AR unissued until the head fully
// retired, keeping the DDR side serial despite two accepted engine reads.
// Contexts in use are the FIFO window qh..qh+qn-1. The scans below return an
// OFFSET inside that window, so add qh for the absolute index -- forgetting the
// offset made the bridge re-issue the retired head's address and the new context
// never received its AR (qn stuck at 1).
/* NCTX=6 非 2 幂：环上加法必须显式回绕（3 位自然回绕是 mod 8，qh=5 时 qh+1
 * 会指到从未分配的槽 6）。c_k = (qh+k) mod 6，isel = (qh+off) mod 6。 */
wire [2:0] c1=(qh>=3'd5)?qh-3'd5:qh+3'd1;
wire [2:0] c2=(qh>=3'd4)?qh-3'd4:qh+3'd2;
wire [2:0] c3=(qh>=3'd3)?qh-3'd3:qh+3'd3;
wire [2:0] c4=(qh>=3'd2)?qh-3'd2:qh+3'd4;
wire [2:0] c5=(qh>=3'd1)?qh-3'd1:qh+3'd5;
wire [3:0] ar_scan = (r_occ[qh]&&!r_aw[qh])?4'd0:(r_occ[c1]&&!r_aw[c1])?4'd1:
                     (r_occ[c2]&&!r_aw[c2])?4'd2:(r_occ[c3]&&!r_aw[c3])?4'd3:
                     (r_occ[c4]&&!r_aw[c4])?4'd4:(r_occ[c5]&&!r_aw[c5])?4'd5:4'd6;
wire       is_h    = ar_scan==4'd0;
wire       is_2    = ar_scan!=4'd6;
wire [3:0] isel_s  = {1'b0,qh} + {1'b0,ar_scan[2:0]};
wire [2:0] isel    = (isel_s>=4'd6) ? isel_s[2:0]-3'd6 : isel_s[2:0];
assign     s_araddr= {r_base[isel][31:4],4'b0};
// r_wd 派生：words_for(addr,beats) = (4·nbeats + addr[3:0] + 15)>>4（省 6x9 FF）
wire [11:0] wd_span_i = {r_nb[isel],2'b00} + {8'b0,r_base[isel][3:0]} + 12'd15;
assign     s_arlen = wd_span_i[11:4] - 8'd1;
assign     s_arsize= 3'd4;
assign     s_arvalid = is_h || is_2;
wire       ar_hand = s_arvalid && s_arready;

// --- upstream wide-R receive: oldest context not fully received, then the second
wire [3:0] rx_scan = (r_occ[qh]&&!r_rr[qh])?4'd0:(r_occ[c1]&&!r_rr[c1])?4'd1:
                     (r_occ[c2]&&!r_rr[c2])?4'd2:(r_occ[c3]&&!r_rr[c3])?4'd3:
                     (r_occ[c4]&&!r_rr[c4])?4'd4:(r_occ[c5]&&!r_rr[c5])?4'd5:4'd6;
wire       rx_h   = rx_scan==4'd0;
wire       rx_2   = rx_scan!=4'd6;
wire [3:0] rsel_s = {1'b0,qh} + {1'b0,rx_scan[2:0]};
wire [2:0] rsel   = (rsel_s>=4'd6) ? rsel_s[2:0]-3'd6 : rsel_s[2:0];
wire       rx_act = rx_scan!=4'd6;
wire       rf_push= s_rvalid && s_rready;
wire [11:0] wd_span_r = {r_nb[rsel],2'b00} + {8'b0,r_base[rsel][3:0]} + 12'd15;
assign     s_rready = rx_act && (rf_cnt[rsel]!=RF_DEPTH)
                      && (rf_win[rsel] < {2'b0,wd_span_r[11:4]});

// --- engine-facing delivery from the head context, in issue order
wire [2:0]  dh = qh;   // must match qh's width: a narrower alias truncated the context id
wire [31:0] d_off = {28'b0,r_base[dh][3:0]} + {23'b0,r_dl[dh],2'b00};
wire [1:0]  d_lane= d_off[3:2];
wire        d_more= r_dl[dh] < r_nb[dh];
wire [9:0]  head_dh = rf_win[dh] - {6'b0,rf_cnt[dh]};   /* 已弹宽字数 = 已收 - 窗内 */
wire        d_hok = r_occ[dh] && (rf_cnt[dh]!=0) && (head_dh=={3'b0,d_off[10:4]});
wire [127:0] d_word;
reg d_valid;
// 2px/拍（与写侧对称）：一拍给 2 个 32 位字（e_rdata[31:0]=第 i 字、[63:32]=第
// i+1 字）。跨 128 位行界（d_lane==3）或 burst 末字只剩 1 字时退化为单字拍——
// 消费端由 (起始地址字对位 + 字号)&3 推导拍宽，无需新握手信号。
wire        d_two  = d_more && (r_dl[dh]+9'd1 < r_nb[dh]) && (d_lane!=2'd3);
assign      e_rvalid = d_more && d_hok && d_valid;
assign      e_rlast  = e_rvalid && d_lastb;
assign      e_rdata  = d_word >> {d_lane,5'b0};   // 低 64 位 = 相邻两字
assign      e_rresp  = r_rsp[dh];
wire        dl_hand  = e_rvalid && e_rready;
// pop the wide word when its last lane is consumed (single@lane3 or pair@lane2),
// or on the burst's final beat
wire        d_lastb = (r_dl[dh] + (d_two?9'd1:9'd0)) == r_nb[dh]-9'd1;
wire        rf_pop   = dl_hand && (d_lastb || (d_lane==2'd3) || (d_two && d_lane==2'd2));
// Fetch the following word on the last lane's handshake. Synchronous RAM
// then sustains one narrow beat per clock without a bubble at word boundaries.
wire d_load=(!d_valid||rf_pop)&&(rf_cnt[dh]>(rf_pop?4'd1:4'd0));
wire [2:0] d_next=rf_rp[dh]+(rf_pop?3'd1:3'd0);
wire [127:0] rf_rdata;
efx_bram_sdp #(.WIDTH(128),.AW(6),.COLW(20)) u_rf_mem(
 .clk(clk),.rclk(clk),
 .we(rf_push),.we_byte(16'hffff),
 .waddr({rsel,rf_wp[rsel]}),.wdata(s_rdata),
 .re(d_load),.raddr({dh,d_next}),.rdata(rf_rdata)
);
assign d_word = rf_rdata;
always @(posedge clk)begin
 if(reset)d_valid<=0;
 else if(d_load)d_valid<=1;
 else if(rf_pop||head_done)d_valid<=0;
end

always @(posedge clk) begin
 if(reset) begin
  qh<=0;qt<=0;qn<=0;
  for(rc=0;rc<NCTX;rc=rc+1) begin
   r_base[rc]<=0;r_nb[rc]<=0;r_dl[rc]<=0;
   r_occ[rc]<=0;r_aw[rc]<=0;r_rr[rc]<=0;r_rsp[rc]<=0;
   rf_wp[rc]<=0;rf_rp[rc]<=0;rf_cnt[rc]<=0;rf_win[rc]<=0;
  end
 end else begin
  // allocate a new engine read into the tail slot
  if(e_arvalid && e_arready) begin
   r_base[qt]<=e_araddr;
   r_nb[qt]  <={1'b0,e_arlen}+9'd1;
   r_dl[qt]  <=0; r_aw[qt]<=0; r_rr[qt]<=0; r_rsp[qt]<=0; r_occ[qt]<=1;
   rf_wp[qt]<=0;rf_rp[qt]<=0;rf_cnt[qt]<=0;rf_win[qt]<=0;
   qt<=(qt==3'd5)?3'd0:qt+3'd1; qn<=qn+4'd1;   /* mod-NCTX 显式回绕 */
  end
  // mark wide AR accepted for the issuing context
  if(ar_hand) r_aw[isel]<=1;
  // push a returning wide word into the receiving context ring
  if(rf_push) begin
   rf_wp[rsel]<=rf_wp[rsel]+3'd1;
   rf_win[rsel]<=rf_win[rsel]+10'd1;
   if(s_rlast) r_rr[rsel]<=1;
   if(s_rresp!=0) r_rsp[rsel]<=s_rresp;
  end
  // deliver a narrow beat / pop a consumed wide word from the head
  if(dl_hand) r_dl[dh]<=r_dl[dh]+(d_two?9'd2:9'd1);
  if(rf_pop) begin rf_rp[dh]<=rf_rp[dh]+3'd1; end
  for(rc=0;rc<NCTX;rc=rc+1)
   rf_cnt[rc]<=rf_cnt[rc]
     + ((rf_push && rsel==rc)?4'd1:4'd0)
     - ((rf_pop  && dh  ==rc)?4'd1:4'd0);
  // retire the finished head and advance the FIFO
  if(head_done) begin r_occ[dh]<=0; qh<=(qh==3'd5)?3'd0:qh+3'd1; qn<=qn-4'd1; end
 end
end
endmodule
