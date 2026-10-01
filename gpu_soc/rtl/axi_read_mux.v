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
module axi_read_mux #(parameter DEPTH=4)(
 input wire clk, reset,
 input wire [31:0] a_addr, b_addr, c_addr, d_addr,
 input wire [7:0] a_len, b_len, c_len, d_len,
 input wire [2:0] a_size, b_size, c_size, d_size,
 input wire a_valid, b_valid, c_valid, d_valid,
 output wire a_ready, b_ready, c_ready, d_ready,
 output wire [127:0] a_data, b_data, c_data, d_data,
 output wire [1:0] a_resp, b_resp, c_resp, d_resp,
 output wire a_last, b_last, c_last, d_last, a_rvalid, b_rvalid, c_rvalid, d_rvalid,
 input wire a_rready, b_rready, c_rready, d_rready,
 output wire [31:0] m_addr,
 output wire [7:0] m_len,
 output wire [2:0] m_size,
 output wire m_valid,
 input wire m_ready,
 input wire [127:0] m_data,
 input wire [1:0] m_resp,
 input wire m_last, m_rvalid,
 output wire m_rready,
 /* 读路径对账探针(2026-10-01):a/b/c 通道 AR 接受数与 R 完成数(r_done)。
  * 判读:ar==dn 且客户端仍等 → 卡在别处;ar>dn → 读悬挂在本模块或 DDR。 */
 output wire [95:0] dbg
);
localparam CW=$clog2(DEPTH+1);
localparam OW=2;                       // owner id: 0=a, 1=b, 2=c
reg [OW*DEPTH-1:0] q;
reg [CW-1:0] cnt;                      // accepted-but-unfinished bursts
reg ar_v;
reg [OW-1:0] ar_owner;
wire [OW-1:0] pick = b_valid ? 2'd1 : (c_valid ? 2'd2 : (d_valid ? 2'd3 : 2'd0));
wire any = a_valid || b_valid || c_valid || d_valid;
/* The latched requester must still be holding its AR valid when the handshake
   fires. After a handshake the client drops valid for a beat while it moves to
   its next burst; taking again on that beat would re-issue the OLD address. */
wire sel_valid = ar_owner==2'd1 ? b_valid : (ar_owner==2'd2 ? c_valid : (ar_owner==2'd3 ? d_valid : a_valid));
/* m_valid includes the locked client's valid so the slave's handshake criterion
   (m_valid & m_ready) is byte-for-byte identical to this mux's ar_take. A client
   holds valid stable from request until it sees ready, so once locked, sel_valid
   stays high through the handshake; this also stops a phantom AR (slave accepts
   while the mux does not count it) that would desync the response owner stream. */
wire ar_take = ar_v && sel_valid && m_ready;
wire r_done  = m_rvalid && m_rready && m_last && cnt!=0;
wire [CW-1:0] cnt_after = cnt + (ar_take ? 1'b1 : 1'b0) - (r_done ? 1'b1 : 1'b0);
wire room_more = cnt_after < DEPTH;    // room to launch yet another AR
/* Load one cycle, handshake the next; after a handshake ar_v drops so the mux
   re-samples a genuinely new client request (new address) rather than gluing
   onto the previous burst's still-held address. */
// Latch as soon as a slot is free and someone is requesting, then HOLD ar_v (owner
// and address stable) until the slave accepts. Requiring m_ready here meant a
// request was never presented while the slave was streaming, so the second
// background read always waited for the first burst to finish.
wire can_load = !ar_v && room_more && any;
/* 防饿死（2026-10-01，与 axi_write_arb 的写侧防饿死对称）：b=扫描输出几乎持续
 * 请求时，pick 的固定优先级会让 c=ring 取指 / a=渲染桥永远拿不到 AR —— 光栅的
 * 背景/纹理读不回来，事务永不完成（板上实测 RA64 冻结、FESTAT=0、固件死等）。
 * c/a 各自计"valid 且未被选中"的拍数，等够 32 拍后在下一个加载边界（can_load，
 * 即 AR 锁存空出的那一拍）强制呈现一次，发完即回归正常优先级。AXI 禁止改变
 * 已呈现的 AR，所以强插只能发生在 can_load 边界，与"呈现即锁住"不变量兼容。 */
reg [5:0] c_wait, a_wait;
wire c_starved = c_wait[5] && c_valid;   // 32 拍未获授权且当前仍在请求
wire a_starved = a_wait[5] && a_valid;
// 两个都饿时让等待更久的一方先走
wire [OW-1:0] force_pick =
 (a_starved && c_starved) ? ((a_wait >= c_wait) ? 2'd0 : 2'd2) :
 a_starved ? 2'd0 :
 c_starved ? 2'd2 : pick;
always @(posedge clk) begin
 if(reset) begin c_wait<=6'd0; a_wait<=6'd0; end
 else begin
  c_wait <= (c_valid && !(can_load && force_pick==2'd2)) ? c_wait+6'd1 : 6'd0;
  a_wait <= (a_valid && !(can_load && force_pick==2'd0)) ? a_wait+6'd1 : 6'd0;
 end
end
// AXI forbids changing an asserted AR, even when a higher-priority client
// arrives. Each client must hold its request until its own ready handshake.
wire [OW-1:0] head = q[OW-1:0];

assign m_addr = ar_owner==2'd1 ? b_addr : (ar_owner==2'd2 ? c_addr : (ar_owner==2'd3 ? d_addr : a_addr));
assign m_len  = ar_owner==2'd1 ? b_len  : (ar_owner==2'd2 ? c_len  : (ar_owner==2'd3 ? d_len  : a_len));
assign m_size = ar_owner==2'd1 ? b_size : (ar_owner==2'd2 ? c_size : (ar_owner==2'd3 ? d_size : a_size));
assign m_valid = ar_v && sel_valid;
assign a_ready = ar_take && ar_owner==2'd0;
assign b_ready = ar_take && ar_owner==2'd1;
assign c_ready = ar_take && ar_owner==2'd2;
assign d_ready = ar_take && ar_owner==2'd3;

assign a_data=m_data; assign b_data=m_data; assign c_data=m_data; assign d_data=m_data;
assign a_resp=m_resp; assign b_resp=m_resp; assign c_resp=m_resp; assign d_resp=m_resp;
assign a_rvalid=(cnt!=0) && head==2'd0 && m_rvalid;
assign b_rvalid=(cnt!=0) && head==2'd1 && m_rvalid;
assign c_rvalid=(cnt!=0) && head==2'd2 && m_rvalid;
assign d_rvalid=(cnt!=0) && head==2'd3 && m_rvalid;
assign a_last=a_rvalid && m_last;
assign b_last=b_rvalid && m_last;
assign c_last=c_rvalid && m_last;
assign d_last=d_rvalid && m_last;
assign m_rready=head==2'd1 ? b_rready : (head==2'd2 ? c_rready : (head==2'd3 ? d_rready : a_rready));

integer k;
reg [OW*DEPTH-1:0] qn;
always @* begin
 qn=q;
 if(r_done) for(k=0;k<DEPTH;k=k+1)
  qn[k*OW+:OW] = (k==DEPTH-1) ? {OW{1'b0}} : q[(k+1)*OW+:OW];
 if(ar_take) qn[(cnt - (r_done?1'b1:1'b0))*OW+:OW] = ar_owner;
end
always @(posedge clk) begin
 if(reset) begin q<=0; cnt<=0; ar_v<=1'b0; ar_owner<=2'd0; end
 else begin
  q<=qn; cnt<=cnt_after;
  if(can_load) begin ar_v<=1'b1; ar_owner<=force_pick; end
  else if(ar_take) ar_v<=1'b0;
 end
end
reg [15:0] a_ar_c, a_dn_c, c_ar_c, c_dn_c, b_ar_c, b_dn_c;
always @(posedge clk) begin
 if(reset) begin a_ar_c<=0; a_dn_c<=0; c_ar_c<=0; c_dn_c<=0; b_ar_c<=0; b_dn_c<=0; end
 else begin
  if(ar_take && ar_owner==2'd0) a_ar_c<=a_ar_c+1'b1;
  if(r_done && head==2'd0)      a_dn_c<=a_dn_c+1'b1;
  if(ar_take && ar_owner==2'd2) c_ar_c<=c_ar_c+1'b1;
  if(r_done && head==2'd2)      c_dn_c<=c_dn_c+1'b1;
  if(ar_take && ar_owner==2'd1) b_ar_c<=b_ar_c+1'b1;
  if(r_done && head==2'd1)      b_dn_c<=b_dn_c+1'b1;
 end
end
assign dbg={b_dn_c,b_ar_c,c_dn_c,c_ar_c,a_dn_c,a_ar_c};
endmodule
