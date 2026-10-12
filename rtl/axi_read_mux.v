`timescale 1ns/1ps
// Split-transaction read mux for up to DEPTH outstanding bursts (default 4)
// across THREE read clients: a=blitter, b=video scanout, c=command-fetch (DDR
// command ring). The DDR returns same-ID responses in the exact order the ARs
// were accepted, so a small owner FIFO records the client id when an AR is
// accepted and the head entry owns the whole R stream until RLAST. A response is
// never redirected before its accepted RLAST.
//
// AR channel: a registered pending-request (ar_v/ar_owner) keeps ARVALID
// independent of ARREADY as AXI requires. Priority (scanout > fetch > blitter)
// is applied only when selecting a new request. Once presented, the request
// stays locked until acceptance, including across higher-priority arrivals.
//
// The DDR port is 128 bits wide; clients use different sizes (scanout/fetch 16 B
// full-width, blitter 4 B narrow), so ARSIZE travels with the burst. DEPTH=1 is
// strict one-at-a-time; DEPTH=2 issues the next AR while a prior R stream returns.
//
// Depth probe (2026-10-01 exp branch): the owner FIFO and counter are
// synthesised at DEPTH_MAX and capped at run time by depth_limit_i
// (0 = DEPTH, the legacy behaviour, bit-for-bit). cnt_o exposes the
// accepted-but-unfinished count so perf_events can attribute an engine AR
// rejection to "pool full" versus "pending latch busy". Pure queue logic: no
// BRAM, the only added gates are the wider shift/comparator -- it must stay
// clear of the qmath division cone on the critical path.
module axi_read_mux #(
 parameter DEPTH=4,
 parameter DEPTH_MAX=8,
 parameter LAT_PROBE=0              // pure round-trip latency accumulators (exp branch only)
)(
 input wire clk, reset,
 input wire [31:0] a_addr, b_addr, c_addr,
 input wire [7:0] a_len, b_len, c_len,
 input wire [2:0] a_size, b_size, c_size,
 input wire a_valid, b_valid, c_valid,
 output wire a_ready, b_ready, c_ready,
 output wire [127:0] a_data, b_data, c_data,
 output wire [1:0] a_resp, b_resp, c_resp,
 output wire a_last, b_last, c_last, a_rvalid, b_rvalid, c_rvalid,
 input wire a_rready, b_rready, c_rready,
 input wire [3:0] depth_limit_i,
 output wire [3:0] cnt_o,
 output wire [27:0] lat_sum_o,
 output wire [19:0] lat_n_o,
 output wire [11:0] lat_max_o,
 output wire [31:0] m_addr,
 output wire [7:0] m_len,
 output wire [2:0] m_size,
 output wire m_valid,
 input wire m_ready,
 input wire [127:0] m_data,
 input wire [1:0] m_resp,
 input wire m_last, m_rvalid,
 output wire m_rready
);
localparam CW=$clog2(DEPTH_MAX+1);
localparam OW=2;                       // owner id: 0=a, 1=b, 2=c
reg [OW*DEPTH_MAX-1:0] q;
reg [CW-1:0] cnt;                      // accepted-but-unfinished bursts
reg ar_v;
reg [OW-1:0] ar_owner;
wire [OW-1:0] pick = b_valid ? 2'd1 : (c_valid ? 2'd2 : 2'd0);
wire any = a_valid || b_valid || c_valid;
/* Run-time pool cap: 0 selects the legacy DEPTH, anything above DEPTH_MAX
   clamps back to DEPTH. WIDTH NOTE: DEPTH_MAX<=15 keeps CW=4 so depth_limit_i
   and eff_depth are the same width; do not raise DEPTH_MAX past 15 silently. */
localparam [3:0] DM4 = DEPTH_MAX;
localparam [3:0] DP4 = DEPTH;
wire [3:0] eff_depth = (depth_limit_i==4'd0 || depth_limit_i>DM4) ? DP4 : depth_limit_i;
/* The latched requester must still be holding its AR valid when the handshake
   fires. After a handshake the client drops valid for a beat while it moves to
   its next burst; taking again on that beat would re-issue the OLD address. */
wire sel_valid = ar_owner==2'd1 ? b_valid : (ar_owner==2'd2 ? c_valid : a_valid);
/* m_valid includes the locked client's valid so the slave's handshake criterion
   (m_valid & m_ready) is byte-for-byte identical to this mux's ar_take. A client
   holds valid stable from request until it sees ready, so once locked, sel_valid
   stays high through the handshake; this also stops a phantom AR (slave accepts
   while the mux does not count it) that would desync the response owner stream. */
wire ar_take = ar_v && sel_valid && m_ready;
wire r_done  = m_rvalid && m_rready && m_last && cnt!=0;
wire [CW-1:0] cnt_after = cnt + (ar_take ? 1'b1 : 1'b0) - (r_done ? 1'b1 : 1'b0);
wire room_more = cnt_after < eff_depth;    // room to launch yet another AR
/* Load one cycle, handshake the next; after a handshake ar_v drops so the mux
   re-samples a genuinely new client request (new address) rather than gluing
   onto the previous burst's still-held address. */
// Latch as soon as a slot is free and someone is requesting, then HOLD ar_v (owner
// and address stable) until the slave accepts. Requiring m_ready here meant a
// request was never presented while the slave was streaming, so the second
// background read always waited for the first burst to finish.
wire can_load = !ar_v && room_more && any;
// AXI forbids changing an asserted AR, even when a higher-priority client
// arrives. Each client must hold its request until its own ready handshake.
wire [OW-1:0] head = q[OW-1:0];

assign m_addr = ar_owner==2'd1 ? b_addr : (ar_owner==2'd2 ? c_addr : a_addr);
assign m_len  = ar_owner==2'd1 ? b_len  : (ar_owner==2'd2 ? c_len  : a_len);
assign m_size = ar_owner==2'd1 ? b_size : (ar_owner==2'd2 ? c_size : a_size);
assign m_valid = ar_v && sel_valid;
assign a_ready = ar_take && ar_owner==2'd0;
assign b_ready = ar_take && ar_owner==2'd1;
assign c_ready = ar_take && ar_owner==2'd2;

assign a_data=m_data; assign b_data=m_data; assign c_data=m_data;
assign a_resp=m_resp; assign b_resp=m_resp; assign c_resp=m_resp;
assign a_rvalid=(cnt!=0) && head==2'd0 && m_rvalid;
assign b_rvalid=(cnt!=0) && head==2'd1 && m_rvalid;
assign c_rvalid=(cnt!=0) && head==2'd2 && m_rvalid;
assign a_last=a_rvalid && m_last;
assign b_last=b_rvalid && m_last;
assign c_last=c_rvalid && m_last;
assign m_rready=head==2'd1 ? b_rready : (head==2'd2 ? c_rready : a_rready);

assign cnt_o = cnt;

/* Pure round-trip latency probe (LAT_PROBE=1 only; the accumulators cost
   ~145 XLR which the 60.8K main build cannot afford). Only the AR that starts
   with an EMPTY pool is measured: its age (beats from downstream acceptance to
   its first R beat) has no queueing in front of it, so lat_* characterize the
   raw DDR round trip. Latched accumulators (sum / samples / max) survive until
   the software rewrites depth_limit_i -- a depth write doubles as the probe's
   baseline reset. */
generate
if (LAT_PROBE) begin : g_lat_probe
reg [15:0] lat_cnt;
reg        lat_first;
reg [27:0] lat_sum;
reg [19:0] lat_n;
reg [11:0] lat_max;
wire r_beat     = m_rvalid && m_rready;
wire ar_first   = ar_take && (cnt == 0);
reg [3:0]  dl_prev;
wire dl_change = (dl_prev != depth_limit_i);
always @(posedge clk) begin
 if(reset) begin
  lat_cnt<=16'h0; lat_first<=1'b0; lat_sum<=28'h0; lat_n<=20'h0; lat_max<=12'h0; dl_prev<=4'h0;
 end else begin
  dl_prev <= depth_limit_i;
  if(dl_change) begin lat_sum<=28'h0; lat_n<=20'h0; lat_max<=12'h0; end
  if(ar_first) begin
   lat_cnt<=16'h0; lat_first<=1'b1;
  end else if(cnt!=0) begin
   lat_cnt <= (lat_cnt==16'hFFFF) ? lat_cnt : lat_cnt+16'd1;
  end
  if(r_beat && lat_first) begin
   lat_first<=1'b0;
   lat_sum <= lat_sum + {16'h0, lat_cnt};
   lat_n   <= lat_n + 20'd1;
   if(lat_cnt > {8'h0, lat_max}) lat_max <= lat_cnt[11:0];
  end
 end
end
assign lat_sum_o = lat_sum;
assign lat_n_o   = lat_n;
assign lat_max_o = lat_max;
end else begin : g_no_lat_probe
assign lat_sum_o = 28'h0;
assign lat_n_o   = 20'h0;
assign lat_max_o = 12'h0;
end
endgenerate

integer k;
reg [OW*DEPTH_MAX-1:0] qn;
always @* begin
 qn=q;
 if(r_done) for(k=0;k<DEPTH_MAX;k=k+1)
  qn[k*OW+:OW] = (k==DEPTH_MAX-1) ? {OW{1'b0}} : q[(k+1)*OW+:OW];
 if(ar_take) qn[(cnt - (r_done?1'b1:1'b0))*OW+:OW] = ar_owner;
end
always @(posedge clk) begin
 if(reset) begin q<=0; cnt<=0; ar_v<=1'b0; ar_owner<=2'd0; end
 else begin
  q<=qn; cnt<=cnt_after;
  if(can_load) begin ar_v<=1'b1; ar_owner<=pick; end
  else if(ar_take) ar_v<=1'b0;
 end
end
endmodule
