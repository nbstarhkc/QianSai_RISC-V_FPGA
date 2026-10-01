`timescale 1ns/1ps
`include "rtl/efx_bram_sdp.v"
// ge_frontend -- P3 GPU front end: element table -> descriptors (ARCHITECTURE 4.2).
//
// Element-table path only (the mass-sprite path of the two-path scheme in
// section 10). Motion pass integrates positions and raises HIT/OOB events;
// expand pass turns each valid on-screen element into one 20-word affine
// descriptor. Verified in ModelSim against a Python golden
// (sim/gen_golden.py + sim/tb_ge_frontend.v): motion 64/64, events identical,
// descriptors word-exact.
//
// Element record (16 B = 4 APB words):
//   w0 x (s32 Q16.16), w1 y (s32 Q16.16), w2 {my, mx} (s16 Q8.8 each),
//   w3 {shape[31:24], angle[23:14], flags[13:8], color[7:0]}
//      shape 8 bits | angle 10 bits (1024 steps, what the games use) |
//      flags 6 bits | colour 8 bits (256-entry palette)
//      flags: bit0 valid, bit1 hit, bit2 oob, bit3 STATIC, bits[5:4] blend family
//      blend family 0..3 = AF_BLEND(3) / AF_ADD(4) / AF_MOD(5) / AF_MAX(6),
//      i.e. the engine's op code minus 3 (rRootage's four families exactly).
//      STATIC: the element does not integrate; {my,mx} carry the destination
//      w/h instead, so a sprite can be any size without a shape-table entry per
//      variant (the ported Kit games need that).
//      angle is 8 bits (256 steps, the resolution the games already use) and is
//      spread over the 1024-entry angle table as angle<<2.
//      color indexes a 256-entry palette.
// Shape entry (16 B): w0 tex_addr, w1 {th,tw}, w2 {ay,ax}, w3 nominal/blend
// Angle table: 1024 x {cos[15:0], sin[15:0]} Q1.15.
// Rotation convention (clockwise, y-down screen), Q16.16:
//   dudx = cos<<1, dudy = sin<<1, dvdx = -(sin<<1), dvdy = cos<<1
// Descriptor: op=4, dst = fb_base + ((y>>16)-ay)*2560 + ((x>>16)-ax)*4,
//   w=tw, h=th, ss=0, ds=2560, u0=ax<<16, v0=ay<<16, tint=palette[color],
//   add=0, cap=32, flags=0. Fully off-screen elements emit nothing (partial
//   ones emit; the engine clips through transparency). z-order = slot order.
// Descriptors stream to cfg_out (80 B per emitted element, sequential) via a
// private 128-bit write master shared on the DDR write port (arb client B).
//
// Table geometry note: COLW=16 primitives only carry a 9-bit address (512 deep),
// so 1024-entry tables MUST use COLW=8 (verified: with COLW=16 the angle table
// read back entries 512 higher than written). The 256-entry shape/event tables
// use COLW=16, which halves their block count with no aliasing.
module ge_frontend(
 input wire clk, reset,
 input wire [15:0] paddr,
 input wire psel, penable, pwrite,
 input wire [31:0] pwdata,
 output reg [31:0] prdata,
 output wire pready, pslverror,
 input wire [95:0] dbg_arb,
 input wire [95:0] dbg_mux,
 /* 描述符推人口(2026-10-01):expand 输出先进内部 BRAM 队列,由 blit_queue
  * 在取指器空闲时拉走——前端不再作为 AXI 写主,绕开 SoC 合并器响应缺陷 */
 output wire        fe_vld,
 output wire [31:0] fe_data,
 output wire        fe_sof,
 output wire        fe_eof,
 input  wire        fe_rdy,
 output wire [31:0] m_awaddr,
 output wire [7:0] m_awlen,
 output wire [2:0] m_awsize,
 output wire m_awvalid, input wire m_awready,
 output wire [127:0] m_wdata,
 output wire [15:0] m_wstrb,
 output wire m_wlast, m_wvalid, input wire m_wready,
 input wire [1:0] m_bresp, input wire m_bvalid, output wire m_bready
);
wire access = psel && penable;
wire write = access && pwrite;
assign pready = 1'b1;
assign pslverror = access && (paddr[1:0] != 2'b00) && (paddr < 8'hA0);

/* 写路径事件计数（2026-10-01，beat 丢失定位）：前端侧 vs 仲裁器 m 侧逐项对账。
   若两侧相等而 DDR 内容仍坏 → 丢弃发生在 SoC 内部合并器；不等 → 仲裁器吃拍。 */
reg [31:0] cnt_wbeat, cnt_wlast, cnt_awh, cnt_b;
wire fe_wbeat = m_wvalid && m_wready;
wire fe_wlast = m_wvalid && m_wready && m_wlast;
wire fe_awh   = m_awvalid && m_awready;
wire fe_bh    = m_bvalid && m_bready;
always @(posedge clk) begin
 if (reset) begin cnt_wbeat<=0; cnt_wlast<=0; cnt_awh<=0; cnt_b<=0; end
 else begin
  if (fe_wbeat) cnt_wbeat <= cnt_wbeat + 1'b1;
  if (fe_wlast) cnt_wlast <= cnt_wlast + 1'b1;
  if (fe_awh)   cnt_awh   <= cnt_awh   + 1'b1;
  if (fe_bh)    cnt_b     <= cnt_b     + 1'b1;
 end
end

// ---------------- state declarations ----------------
localparam [1:0] M_IDLE=2'd0, M_RUN=2'd1;
localparam [2:0] X_IDLE=3'd0, X_ELEM=3'd1, X_ECAP=3'd2, X_SCAP=3'd3, X_EMIT=3'd4, X_DRAIN=3'd5;
localparam [1:0] W_IDLE=2'd0, W_STREAM=2'd1;  /* 描述符直推引擎 fe 口 */
reg [15:0] cfg_n;
reg [31:0] cfg_px, cfg_py, cfg_hw, cfg_hh, cfg_bx, cfg_by, cfg_fb, cfg_out;

reg [31:0] cfg_dflags;
reg done_m, done_x, ev_ovf;
reg [8:0] ev_count;
reg kick_m_r, kick_x_r, kick_slot_load;
reg [31:0] cfg_slot_val;
reg [9:0] ew_idx, aw_idx;
reg [7:0] sw_idx;
reg [1:0] m_state;
reg [10:0] m_idx;
reg [31:0] m_x, m_y, m_e2, m_e3;
reg [2:0] x_state;
reg [10:0] x_idx;
reg [31:0] xe0, xe1, xe2, xe3;          // element captured for this element
reg [31:0] xs0, xs1, xs2, xs3, xa;      // shape/angle captured for the same element
reg [10:0] x_out_cnt;                 // descriptors emitted this pass
reg [31:0] x_slot_base;                // monotonic ring slot base (see below)
reg [1:0] w_state;
reg [4:0] w_beat;
reg [127:0] w_b0, w_b1, w_b2, w_b3, w_b4;
reg [10:0] w_slot;
reg w_fault;
reg [8:0] ev_wp, ev_rp;
wire m_active = (m_state != M_IDLE);
wire x_active = (x_state != X_IDLE);
wire w_idle    = (w_state == W_IDLE) && fe_rdy;   /* 引擎 fe 口就绪才能递描述符 */
wire w_drained = (w_state == W_IDLE);            /* 最后一个字被 fe 口收走即完成 */

// ---------------- element table: 4 word-lanes x 1024 ----------------
wire x_sel = (x_state == X_ELEM);       // expand owns the read port here
wire [9:0] er_addr = m_active ? m_idx[9:0] : (x_sel ? x_idx[9:0] : ew_idx);
wire [31:0] e0_q, e1_q, e2_q, e3_q;
wire e_we0 = write && paddr[7:0] == 8'h44;
wire e_we1 = write && paddr[7:0] == 8'h48;
wire e_we2 = write && paddr[7:0] == 8'h4c;
wire e_we3 = write && paddr[7:0] == 8'h50;
wire mr_we;
wire [9:0] mr_addr;
wire [31:0] mr_w0, mr_w1, mr_w3;
efx_bram_sdp #(.WIDTH(32),.AW(10),.COLW(8)) u_e0(
 .clk(clk),.rclk(clk),
 .we(e_we0 || mr_we),.we_byte(4'hf),.waddr(mr_we ? mr_addr : ew_idx),
 .wdata(e_we0 ? pwdata : mr_w0),
 .re(1'b1),.raddr(er_addr),.rdata(e0_q));
efx_bram_sdp #(.WIDTH(32),.AW(10),.COLW(8)) u_e1(
 .clk(clk),.rclk(clk),
 .we(e_we1 || mr_we),.we_byte(4'hf),.waddr(mr_we ? mr_addr : ew_idx),
 .wdata(e_we1 ? pwdata : mr_w1),
 .re(1'b1),.raddr(er_addr),.rdata(e1_q));
efx_bram_sdp #(.WIDTH(32),.AW(10),.COLW(8)) u_e2(
 .clk(clk),.rclk(clk),
 .we(e_we2),.we_byte(4'hf),.waddr(ew_idx),.wdata(pwdata),
 .re(1'b1),.raddr(er_addr),.rdata(e2_q));
efx_bram_sdp #(.WIDTH(32),.AW(10),.COLW(8)) u_e3(
 .clk(clk),.rclk(clk),
 .we(e_we3 || mr_we),.we_byte(4'hf),.waddr(mr_we ? mr_addr : ew_idx),
 .wdata(e_we3 ? pwdata : mr_w3),
 .re(1'b1),.raddr(er_addr),.rdata(e3_q));

// ---------------- shape table: 4 word-lanes x 256 ----------------
// The meta address is driven combinationally from the element BRAM output
// during X_ECAP, so its data is ready to capture on the next state (X_SCAP):
// element and meta provably describe the same element.
wire [7:0] shape_rd = (x_state == X_ECAP) ? e3_q[31:24] : sw_idx;
wire [9:0] ang_rd   = (x_state == X_ECAP) ? e3_q[23:14] : aw_idx;   // 1024-step angle
wire [31:0] s0_q, s1_q, s2_q, s3_q;
efx_bram_sdp #(.WIDTH(32),.AW(8),.COLW(16)) u_s0(
 .clk(clk),.rclk(clk),
 .we(write&&paddr[7:0]==8'h64),.we_byte(4'hf),.waddr(sw_idx),.wdata(pwdata),
 .re(1'b1),.raddr(shape_rd),.rdata(s0_q));
efx_bram_sdp #(.WIDTH(32),.AW(8),.COLW(16)) u_s1(
 .clk(clk),.rclk(clk),
 .we(write&&paddr[7:0]==8'h68),.we_byte(4'hf),.waddr(sw_idx),.wdata(pwdata),
 .re(1'b1),.raddr(shape_rd),.rdata(s1_q));
efx_bram_sdp #(.WIDTH(32),.AW(8),.COLW(16)) u_s2(
 .clk(clk),.rclk(clk),
 .we(write&&paddr[7:0]==8'h6c),.we_byte(4'hf),.waddr(sw_idx),.wdata(pwdata),
 .re(1'b1),.raddr(shape_rd),.rdata(s2_q));
efx_bram_sdp #(.WIDTH(32),.AW(8),.COLW(16)) u_s3(
 .clk(clk),.rclk(clk),
 .we(write&&paddr[7:0]==8'h70),.we_byte(4'hf),.waddr(sw_idx),.wdata(pwdata),
 .re(1'b1),.raddr(shape_rd),.rdata(s3_q));

// ---------------- angle table: 1024 x {cos,sin} ----------------
wire [31:0] a_q;
efx_bram_sdp #(.WIDTH(32),.AW(10),.COLW(8)) u_ang(
 .clk(clk),.rclk(clk),
 .we(write&&paddr[7:0]==8'h84),.we_byte(4'hf),.waddr(aw_idx),.wdata(pwdata),
 .re(1'b1),.raddr(ang_rd),.rdata(a_q));

// ---------------- event FIFO: one word per event ----------------
wire ev_we;
wire [31:0] ev_data;
wire ev_pop = access && !write && paddr[7:0] == 8'h30;
wire [31:0] ev_q;
efx_bram_sdp #(.WIDTH(32),.AW(8),.COLW(16)) u_ev(
 .clk(clk),.rclk(clk),
 .we(ev_we),.we_byte(4'hf),.waddr(ev_wp),.wdata(ev_data),
 .re(1'b1),.raddr(ev_rp),.rdata(ev_q));

// ---------------- motion pass ----------------
wire [10:0] m_last = {1'b0, cfg_n} + 11'd2;    // idle when m_idx reaches this
always @(posedge clk) begin
 if (reset) begin
  m_state <= M_IDLE; m_idx <= 0; done_m <= 0;
 end else if (m_state == M_IDLE) begin
  if (kick_m_r && !x_active) begin m_state <= M_RUN; m_idx <= 0; done_m <= 0; end  // cleared here: single driver
 end else begin
  m_idx <= m_idx + 1'b1;
  if (m_idx == m_last) begin m_state <= M_IDLE; done_m <= 1; end
 end
end
// During position i: e*_q = elem(i-1); capture regs hold elem(i-2).
// Write-back of elem(i-2) at the edge ending position i, i in [2, n+1].
wire m_cap = (m_state == M_RUN) && (m_idx <= {1'b0,cfg_n});
wire m_fin = (m_state == M_RUN) && (m_idx >= 11'd2) && (m_idx <= {1'b0,cfg_n} + 11'd1);
wire [10:0] m_cur = m_idx - 11'd2;
always @(posedge clk) begin
 if (m_cap) begin m_x <= e0_q; m_y <= e1_q; m_e2 <= e2_q; m_e3 <= e3_q; end
end
wire [15:0] me_mx = m_e2[15:0], me_my = m_e2[31:16];
wire m_static = m_e3[11];                 // flags bit3: {my,mx} is a size, not velocity
wire [31:0] me_x = m_static ? m_x : (m_x + {{8{me_mx[15]}}, me_mx, 8'b0});
wire [31:0] me_y = m_static ? m_y : (m_y + {{8{me_my[15]}}, me_my, 8'b0});
wire me_oob = ($signed(me_x) > $signed(cfg_bx)) || ($signed(me_x) < -$signed(cfg_bx)) ||
              ($signed(me_y) > $signed(cfg_by)) || ($signed(me_y) < -$signed(cfg_by));
wire [31:0] me_dx = me_x - cfg_px, me_dy = me_y - cfg_py;
wire me_hit = !me_oob &&
  ($signed(me_dx) <= $signed(cfg_hw)) && ($signed(me_dx) >= -$signed(cfg_hw)) &&
  ($signed(me_dy) <= $signed(cfg_hh)) && ($signed(me_dy) >= -$signed(cfg_hh));
wire [7:0] mflags_old = m_e3[15:8];
wire [7:0] mflags_new = me_oob ? {mflags_old[7:3], 1'b1, mflags_old[1], 1'b0}
                               : {mflags_old[7:3], mflags_old[2],
                                  me_hit | mflags_old[1], mflags_old[0]};
assign mr_we   = m_fin;
assign mr_addr = m_cur[9:0];
assign mr_w0   = me_x;
assign mr_w1   = me_y;
assign mr_w3   = {m_e3[31:16], mflags_new, m_e3[7:0]};
assign ev_we   = m_fin && (me_hit || me_oob) && ev_count < 9'd255;
assign ev_data = {me_oob ? 8'h02 : 8'h01, 14'b0, m_cur[9:0]};
always @(posedge clk) begin
 if (reset) begin ev_wp <= 0; ev_rp <= 0; ev_count <= 0; ev_ovf <= 0; end
 else begin
  if (ev_we) begin ev_wp <= ev_wp + 1'b1; ev_count <= ev_count + 1'b1; end
  if (ev_we && ev_count == 9'd254) ev_ovf <= 1;
  if (ev_pop && ev_count != 0) begin ev_rp <= ev_rp + 1'b1; ev_count <= ev_count - 1'b1; end
 end
end

// ---------------- palette: 256 x 32 in BRAM (registers would cost 8K FFs) ----
wire pal_sel_w = (paddr[11:8] >= 4'h9) && (paddr[11:8] <= 4'hC);   // 1 KiB palette window
wire pal_wr = write && pal_sel_w;
wire [7:0] pal_idx = paddr[9:2] - 8'h40;      // 0x900 >> 2 == 0x40
wire [7:0] pal_raddr = (psel && pal_sel_w) ? pal_idx : xe3[7:0];
wire [31:0] pal_q;
efx_bram_sdp #(.WIDTH(32),.AW(8),.COLW(16)) u_palette(
 .clk(clk),.rclk(clk),
 .we(pal_wr),.we_byte(4'hf),.waddr(pal_idx),.wdata(pwdata),
 .re(1'b1),.raddr(pal_raddr),.rdata(pal_q));

// ---------------- expand pass (explicit fetch FSM) ----------------
// X_ELEM: present the element address.
// X_ECAP: capture the element; the shape/angle address is driven from that very
//         element's BRAM output, so the meta read starts here.
// X_SCAP: capture shape/angle of the same element.
// X_EMIT: compute the descriptor; hand it to the writer (stall while busy).
// X_DRAIN: last element handed off, wait for the writer to drain, then done.
wire [127:0] beat0, beat1, beat2, beat3, beat4;
wire x_static = xe3[11];                               // flags bit3 (w3[11]): no integration
wire [1:0] x_afop = xe3[13:12];                        // blend family (see w3 layout)
/* 2026-10-01 修正:引擎按 add[26:24] 解码混合族,取值必须是 3..6
   (AF_BLEND/ADD/MOD/MAX,见 blit_dma.v:266)。元素记录里只存 0..3 的族号,
   这里必须 +3 转成引擎 op —— 漏了这一步会让 BLEND 弹变成 op0(不混合),
   整块贴图被当实心画出来(板上表现为硬边方块弹)。 */
wire [2:0] x_blend = {1'b0, x_afop} + 3'd3;
/* Shape geometry (texture size + anchor) always comes from the shape table;
   STATIC elements only override the DESTINATION size with {my,mx}. */
wire [15:0] sh_tw = xs1[15:0], sh_th = xs1[31:16];
wire [15:0] x_tw = x_static ? xe2[15:0] : sh_tw;
wire [15:0] x_th = x_static ? xe2[31:16] : sh_th;
wire [15:0] x_ax = xs2[15:0], x_ay = xs2[31:16];
wire [15:0] x_cos = xa[31:16], x_sin = xa[15:0];
/* 纹理步长 = cos/sin × 比例。比例由固件预烘进形状表第 4 字(s3):
 *   s3[15:0]  = 贴图宽 / 映射后目标宽  (Q2.14)
 *   s3[31:16] = 贴图高 / 映射后目标高  (Q2.14)
 * 这一项是必须的:CPU 路径的 du = ia*(4/3)(逆矩阵含 640x480->480x360 的 4/3
 * 与精灵自身缩放),元素路径原来只给 cos/sin(1 texel/像素) → 采样率错,
 * 画出来是实心块(板上实测)。Q1.15 × Q2.14 = Q3.29, >>13 得 Q16.16。 */
wire [15:0] step_u = xs3[15:0], step_v = xs3[31:16];
wire signed [15:0] x_cos_s = x_cos, x_sin_s = x_sin;
wire signed [31:0] du_c = x_cos_s * $signed({1'b0, step_u});
wire signed [31:0] du_s = x_sin_s * $signed({1'b0, step_u});
wire signed [31:0] dv_c = x_cos_s * $signed({1'b0, step_v});
wire signed [31:0] dv_s = x_sin_s * $signed({1'b0, step_v});
wire [31:0] dudx = du_c >>> 13;      // Q16.16 每像素 u 步长
wire [31:0] dudy = du_s >>> 13;      // 每行 u 步长
wire [31:0] dvdx = -dv_s >>> 13;     // 每像素 v 步长
wire [31:0] dvdy = dv_c >>> 13;      // 每行 v 步长
wire [15:0] scr_x = xe0[31:16], scr_y = xe1[31:16];
wire [15:0] dsx = scr_x - x_ax;
wire [15:0] dsy = scr_y - x_ay;
wire x_valid = xe3[8];                                 // flags bit0 (w3[8])
wire [15:0] scr_w = cfg_bx[31:16], scr_h = cfg_by[31:16];
/* Clip the sprite to the screen. Without this a sprite whose top-left lands
   off-screen would produce a destination outside the framebuffer: the engine
   rejects it (fault) and, worse, a partially off-screen quad would write past
   the framebuffer into whatever follows it in DDR. Clipping adjusts the
   destination, the visible w/h and the texture origin (u0/v0 advance by the
   clipped amount along the affine step). */
wire signed [16:0] dsx_s = {dsx[15], dsx};
wire signed [16:0] dsy_s = {dsy[15], dsy};
wire signed [16:0] tw_s  = {1'b0, x_tw};
wire signed [16:0] th_s  = {1'b0, x_th};
wire signed [16:0] scrw_s = {1'b0, scr_w};
wire signed [16:0] scrh_s = {1'b0, scr_h};
wire signed [16:0] dx0_s = dsx_s[16] ? -dsx_s : 17'sd0;      // clipped left
wire signed [16:0] dy0_s = dsy_s[16] ? -dsy_s : 17'sd0;      // clipped top
wire signed [16:0] dx1_s = (dsx_s + tw_s) - scrw_s;          // clipped right
wire signed [16:0] dy1_s = (dsy_s + th_s) - scrh_s;          // clipped bottom
wire signed [16:0] visw_s = tw_s - dx0_s - (dx1_s[16] ? 17'sd0 : dx1_s);
wire signed [16:0] vish_s = th_s - dy0_s - (dy1_s[16] ? 17'sd0 : dy1_s);
wire onscreen = (visw_s > 17'sd0) && (vish_s > 17'sd0);
wire x_emit = (x_state == X_EMIT) && x_valid && onscreen;
wire [15:0] x_dx0 = dx0_s[15:0], x_dy0 = dy0_s[15:0];
wire [15:0] vis_w = visw_s[15:0], vis_h = vish_s[15:0];
wire [15:0] c_dsx = dsx + x_dx0;               // >= 0 after clipping
wire [15:0] c_dsy = dsy + x_dy0;
wire [31:0] dsy_ext = {{16{c_dsy[15]}}, c_dsy};
wire [31:0] dsx_ext = {{16{c_dsx[15]}}, c_dsx};
wire [31:0] dst_addr = cfg_fb + (dsy_ext << 11) + (dsy_ext << 9) + (dsx_ext << 2);
/* 纹理原点 = 目标左上角对应的纹理坐标 = (0,0)。
 * 修正(2026-10-01):原来写成 u0 = ax<<16 —— 那是把锚点当成了纹理原点。
 * CPU 路径(rr_port.c: geom_hw/sw)的 u0 = ia*(x0-cx)+ib*(y0-cy)+ax*65536,
 * 未旋转未缩放时 x0-cx = -ax,所以 u0 = 0。写成 ax 会让采样从贴图中间开始、
 * 走出贴图边界读到邻居图集内容(板上表现为实心方块弹)。
 * 锚点只用于"元素位置 -> 目标左上角"的偏移(见 dst 的 dsx=scr_x-x_ax)。 */
/* +32768 = 半纹素。CPU 路径 geom_hw/sw 的 u0/v0 都带这个 +32768 舍入项
   (u0 = ia*(x0-cx)+ib*(y0-cy)+ax*65536+32768),漏掉会让采样整体偏半纹素
   —— 板上表现为弹幕"错位"、精灵边缘与 CPU 路径对不上。 */
wire [31:0] x_u0 = 32'd32768 + ({16'b0, x_dx0} * dudx) + ({16'b0, x_dy0} * dudy);
wire [31:0] x_v0 = 32'd32768 + ({16'b0, x_dx0} * dvdx) + ({16'b0, x_dy0} * dvdy);
assign beat0 = {{16'b0, vis_w}, dst_addr, xs0, 32'd4};
assign beat1 = {32'd0, 32'h00000a00, 32'd0, {16'b0, vis_h}};   // w7 colour, w6 ds, w5 ss, w4 h
assign beat2 = {{sh_th, sh_tw}, 32'd32, cfg_dflags, 32'd0};   // w11 tex, w10 cap, w9 flags, w8 key
assign beat3 = {dvdx, dudx, x_v0, x_u0};
assign beat4 = {32'h80000000 | ({26'b0, x_blend} << 24), pal_q, dvdy, dudy};  // w19 add: op family 3..6
wire x_last = (x_idx == {1'b0, cfg_n} - 11'd1);
wire x_hand = x_emit && w_idle;
/* 调试:抓取最后一次交给 writer 的描述符 20 个字(APB 0xB0..0xC3 只读) */
reg [31:0] cap_w [0:19];
integer ci;
always @(posedge clk) begin
 if (reset) begin for (ci=0;ci<20;ci=ci+1) cap_w[ci] <= 0; end
 else if (x_hand) begin
  cap_w[0]<=beat0[31:0];  cap_w[1]<=beat0[63:32]; cap_w[2]<=beat0[95:64]; cap_w[3]<=beat0[127:96];
  cap_w[4]<=beat1[31:0];  cap_w[5]<=beat1[63:32]; cap_w[6]<=beat1[95:64]; cap_w[7]<=beat1[127:96];
  cap_w[8]<=beat2[31:0];  cap_w[9]<=beat2[63:32]; cap_w[10]<=beat2[95:64]; cap_w[11]<=beat2[127:96];
  cap_w[12]<=beat3[31:0]; cap_w[13]<=beat3[63:32]; cap_w[14]<=beat3[95:64]; cap_w[15]<=beat3[127:96];
  cap_w[16]<=beat4[31:0]; cap_w[17]<=beat4[63:32]; cap_w[18]<=beat4[95:64]; cap_w[19]<=beat4[127:96];
 end
end

wire x_advance = (x_state == X_EMIT) && (!x_emit || w_idle);
always @(posedge clk) begin
 if (reset) begin
  x_state <= X_IDLE; x_idx <= 0; done_x <= 0;
  xe0 <= 0; xe1 <= 0; xe2 <= 0; xe3 <= 0; xs0 <= 0; xs1 <= 0; xs2 <= 0; xs3 <= 0; xa <= 0;
 end else case (x_state)
  X_IDLE: if (kick_x_r && !m_active) begin
   x_idx <= 0;
   done_x <= 0;                       // cleared on kick: single driver, pollable
   x_state <= (cfg_n == 0) ? X_DRAIN : X_ELEM;
  end
  X_ELEM: x_state <= X_ECAP;
  X_ECAP: begin
   xe0 <= e0_q; xe1 <= e1_q; xe2 <= e2_q; xe3 <= e3_q;
   x_state <= X_SCAP;
  end
  X_SCAP: begin
   xs0 <= s0_q; xs1 <= s1_q; xs2 <= s2_q; xs3 <= s3_q; xa <= a_q;
   x_state <= X_EMIT;
  end
  X_EMIT: if (x_advance) begin
   if (x_last) x_state <= X_DRAIN;
   else begin x_idx <= x_idx + 1'b1; x_state <= X_ELEM; end
  end
  X_DRAIN: if (w_drained) begin done_x <= 1; x_state <= X_IDLE; end
  default: x_state <= X_IDLE;
 endcase
end

// ---------------- descriptor writer (2026-10-01: 直推引擎版) ----------------
/* 描述符不经 AXI 写 DDR:20 字在寄存器里直接串行推进 blit_queue 的 fe 人口,
 * 队列反压时 expand 停等。外部 DDR 写口回到"CPU+光栅"的已验证形态。 */
assign m_awsize = 3'd4;
assign m_awlen = 8'd0;
assign m_wstrb = 16'hffff;
assign m_awaddr = 32'b0;
assign m_awvalid = 1'b0;
assign m_wdata = 128'b0;
assign m_wlast = 1'b0;
assign m_wvalid = 1'b0;
assign m_bready = 1'b0;

reg [31:0] w_word;
always @* case (w_beat)
 5'd0: w_word = w_b0[31:0];   5'd1: w_word = w_b0[63:32];
 5'd2: w_word = w_b0[95:64];  5'd3: w_word = w_b0[127:96];
 5'd4: w_word = w_b1[31:0];   5'd5: w_word = w_b1[63:32];
 5'd6: w_word = w_b1[95:64];  5'd7: w_word = w_b1[127:96];
 5'd8: w_word = w_b2[31:0];   5'd9: w_word = w_b2[63:32];
 5'd10: w_word = w_b2[95:64]; 5'd11: w_word = w_b2[127:96];
 5'd12: w_word = w_b3[31:0];  5'd13: w_word = w_b3[63:32];
 5'd14: w_word = w_b3[95:64]; 5'd15: w_word = w_b3[127:96];
 5'd16: w_word = w_b4[31:0];  5'd17: w_word = w_b4[63:32];
 5'd18: w_word = w_b4[95:64]; default: w_word = w_b4[127:96];
endcase

wire fe_accept = fe_vld && fe_rdy;
always @(posedge clk) begin
 if (reset) begin
  w_state <= W_IDLE; w_beat <= 0; x_out_cnt <= 0; x_slot_base <= 0;
  w_b0 <= 0; w_b1 <= 0; w_b2 <= 0; w_b3 <= 0; w_b4 <= 0; w_slot <= 0; w_fault <= 0;
 end else begin
  if (kick_x_r) begin
   x_slot_base <= kick_slot_load ? cfg_slot_val : (x_slot_base + x_out_cnt);
   x_out_cnt <= 0;
  end else if (x_hand) x_out_cnt <= x_out_cnt + 1'b1;
  case (w_state)
   W_IDLE: if (x_hand) begin
    w_b0 <= beat0; w_b1 <= beat1; w_b2 <= beat2; w_b3 <= beat3; w_b4 <= beat4;
    w_slot <= x_out_cnt;
    w_beat <= 0;
    w_state <= W_STREAM;
   end
   W_STREAM: if (fe_accept) begin
    w_beat <= w_beat + 1'b1;
    if (w_beat == 5'd19) w_state <= W_IDLE;
   end
  endcase
 end
end

// ---- fe 推人口字流 ----
reg fe_sof_r, fe_eof_r;
always @(posedge clk) begin
 if (reset) begin fe_sof_r <= 1'b0; fe_eof_r <= 1'b0; end
 else begin
  fe_sof_r <= (w_state == W_STREAM) && (w_beat == 5'd0) && !fe_accept;
  fe_eof_r <= (w_state == W_STREAM) && (w_beat == 5'd19);
 end
end
assign fe_vld = (w_state == W_STREAM);
assign fe_data = w_word;
assign fe_sof = (w_state == W_STREAM) && (w_beat == 5'd0);
assign fe_eof = (w_state == W_STREAM) && (w_beat == 5'd19);

// ---------------- APB ----------------
wire pal_sel = pal_sel_w;                   // 256 x 32b palette window
wire [31:0] status = {20'b0, ev_ovf | w_fault, done_x, done_m, ev_count};
always @* begin
 if (pal_sel) prdata = pal_q;
 else case (paddr[7:0])
  8'h00: prdata = 32'h31454647;              // GFE1
  8'h04: prdata = status;
  8'h08: prdata = {16'b0, cfg_n};
  8'h0c: prdata = cfg_px;
  8'h10: prdata = cfg_py;
  8'h14: prdata = cfg_hw;
  8'h18: prdata = cfg_hh;
  8'h1c: prdata = cfg_bx;
  8'h20: prdata = cfg_by;
  8'h24: prdata = cfg_fb;
  8'h28: prdata = cfg_out;
  8'h30: prdata = ev_q;
  8'h34: prdata = {21'b0, x_out_cnt};   // descriptors emitted this expand pass
  8'h38: prdata = cfg_dflags;
  8'h3c: prdata = x_slot_base;
  /* 写路径卡死探针（2026-10-01，只读）：[1:0] w_state / [4:2] x_state /
     [5] m_awvalid [6] m_awready [7] m_wvalid [8] m_wready [9] m_bvalid /
     [10] arb m_awvalid [11] arb m_awready [12] a_wants [13] b_starved
     [14] b_awvalid [15] owner_b [16] a_owns。
     W_AW 且 awvalid&&!awready = 仲裁没授权或 SoC awready 卡 0（看 arb 位区分）。 */
  8'h7c: prdata = {15'b0, dbg_arb[6:0], m_bvalid, m_wready, m_wvalid, m_awready, m_awvalid,
                   x_state, w_state};
  8'h54: prdata = dbg_arb[31:0];    /* arb m 侧 W beat 计数 */
  8'h58: prdata = dbg_arb[63:32];   /* arb m 侧 wlast 计数 */
  8'h5c: prdata = dbg_arb[95:64];   /* arb m 侧 AW 握手计数 */
  8'ha0: prdata = dbg_mux[31:0];    /* 读 mux: a 通道 ar/dn 计数 */
  8'ha4: prdata = dbg_mux[63:32];   /* 读 mux: c 通道 ar/dn 计数 */
  8'ha8: prdata = dbg_mux[95:64];   /* 读 mux: b 通道 ar/dn 计数 */
  8'h60: prdata = cnt_wbeat;        /* 前端侧 W beat 计数 */
  8'h94: prdata = cnt_wlast;        /* 前端侧 wlast 计数 */
  8'h98: prdata = cnt_awh;          /* 前端侧 AW 握手计数 */
  8'h9c: prdata = cnt_b;            /* 前端侧 B 响应计数 */
  8'hb0: prdata = cap_w[0];
  8'hb4: prdata = cap_w[1];
  8'hb8: prdata = cap_w[2];
  8'hbc: prdata = cap_w[3];
  8'hc0: prdata = cap_w[4];
  8'hc4: prdata = cap_w[5];
  8'hc8: prdata = cap_w[6];
  8'hcc: prdata = cap_w[7];
  8'hd0: prdata = cap_w[8];
  8'hd4: prdata = cap_w[9];
  8'hd8: prdata = cap_w[10];
  8'hdc: prdata = cap_w[11];
  8'he0: prdata = cap_w[12];
  8'he4: prdata = cap_w[13];
  8'he8: prdata = cap_w[14];
  8'hec: prdata = cap_w[15];
  8'hf0: prdata = cap_w[16];
  8'hf4: prdata = cap_w[17];
  8'hf8: prdata = cap_w[18];
  8'hfc: prdata = cap_w[19];
  8'h44: prdata = e0_q;
  8'h48: prdata = e1_q;
  8'h4c: prdata = e2_q;
  8'h50: prdata = e3_q;
  8'h64: prdata = s0_q;
  8'h68: prdata = s1_q;
  8'h6c: prdata = s2_q;
  8'h70: prdata = s3_q;
  8'h84: prdata = a_q;
  default: prdata = 32'b0;
 endcase
end
always @(posedge clk) begin
 if (reset) begin
  cfg_n <= 0; cfg_px <= 0; cfg_py <= 0; cfg_hw <= 0; cfg_hh <= 0;
  cfg_bx <= 0; cfg_by <= 0; cfg_fb <= 0; cfg_out <= 0;
  /* default: dual sampler (flags[13]). Measured on board: 418 -> 289 cycles per
     16x16 sprite (31% faster) with bit-identical pixels, so every descriptor the
     front end emits gets it unless software overrides 0x38. */
  cfg_dflags <= 32'h00002000;
  ew_idx <= 0; sw_idx <= 0; aw_idx <= 0;
  kick_m_r <= 0; kick_x_r <= 0; kick_slot_load <= 0;
 end else begin
  kick_m_r <= 1'b0; kick_x_r <= 1'b0;
  if (write && pal_sel_w) begin end          // palette writes go to the BRAM above
  else if (write) begin
   case (paddr[7:0])
    8'h08: cfg_n <= pwdata[15:0];
    8'h0c: cfg_px <= pwdata;
    8'h10: cfg_py <= pwdata;
    8'h14: cfg_hw <= pwdata;
    8'h18: cfg_hh <= pwdata;
    8'h1c: cfg_bx <= pwdata;
    8'h20: cfg_by <= pwdata;
    8'h24: cfg_fb <= pwdata;
    8'h28: cfg_out <= pwdata;
    8'h38: cfg_dflags <= pwdata;
    8'h3c: cfg_slot_val <= pwdata;   // ring resync value (loaded on the next kick)
    8'h40: ew_idx <= pwdata[9:0];
    8'h50: ew_idx <= ew_idx + 1'b1;        // auto-advance after word3
    8'h60: sw_idx <= pwdata[7:0];
    8'h70: sw_idx <= sw_idx + 1'b1;
    8'h80: aw_idx <= pwdata[9:0];
    8'h84: aw_idx <= aw_idx + 1'b1;
    8'h2c: begin
     kick_m_r <= pwdata[0];
     kick_x_r <= pwdata[1];
     kick_slot_load <= pwdata[1] & pwdata[3];   // bit3: resync the ring base
    end
    default: begin end
   endcase
  end
 end
end
endmodule
