// Include the affine units from this registered project source as well: the
// Efinity GUI can retain an older XML file list across external source edits.
`include "sprite_cache.v"
`include "sprite_tint.v"
`include "blit_bram_sdp.v"
`include "pixel_pair.v"
`timescale 1ns/1ps
// ARGB8888 blit engine: APB3 commands, AXI4 INCR bursts, ping-pong block buffers.
// DMA is restricted to reserved DDR 0x00100000..0x007fffff. COPY/BLEND are non-overlapping.
// op=1 Solid Fill, op=2 Block Copy, op=3 Alpha Blend; keying (flags bit0) applies to
// copy and blend, compares RGB24 only, and combines freely with blending.
// 0x48 sets the per-block burst cap in beats (reset 32, max 256). The cap stays
// low by default: long fills raise
// DDR write pressure enough to starve the scanout reads shared through the SoC
// master port, which shows up as display underflow.
//
// The read and write paths are separate engines joined by two block buffers
// (ping-pong): while the write engine streams block N, the read engine fills
// block N+1. The AXI read and write channels are physically separate, so this
// is concurrency rather than reordering; read-ahead is bounded to one block.
// Per-pixel math lives in pixel_operator.
//
// This module talks plain 32-bit AXI (SIZE=2): the DDR master port is 128 bits
// wide, but the SoC there requires full-width transfers, so blit_axi_bridge
// widens the engine traffic at the port boundary.
module blit_engine #(parameter FAST_FILL=0, parameter TILE_BUFFER=0)(
 input wire clk, reset, ddr_ready,
 input wire [15:0] paddr,
 input wire psel, penable, pwrite,
 input wire [31:0] pwdata,
 output reg [31:0] prdata,
 output wire pready, pslverror, irq,
 output wire [31:0] m_awaddr,
 output wire [7:0] m_awlen,
 output wire m_awvalid, input wire m_awready,
 output wire [63:0] m_wdata,
 output wire [7:0]  m_wstrb,
 output wire m_wlast, m_wvalid, input wire m_wready,
 input wire [1:0] m_bresp, input wire m_bvalid, output wire m_bready,
 output wire [31:0] m_araddr,
 output wire [7:0] m_arlen,
 output wire m_arvalid, input wire m_arready,
 input wire [63:0] m_rdata,
 input wire [1:0] m_rresp,
 input wire m_rlast, m_rvalid, output wire m_rready,
 output wire m_fill,
 output wire [31:0] m_fill_color,
 output wire [13:0] perf_events
);
localparam IDLE=0, CHECK_MUL=1, CHECK_ADD=2, CHECK=3, RUN=4, CACHE_START=5, CACHE_WAIT=6;
localparam R_IDLE=0, R_BG_AR=1, R_BG_RD=2, R_SRC_AR=3, R_SRC_RD=4, R_PUBLISH=5, R_DONE=6, R_SAMPLE=7;
localparam W_IDLE=0, W_WA=1, W_WD=2, W_WB=3;
reg [2:0] state;
reg [2:0] r_state, w_state;
reg done, error;
reg [31:0] error_code, cycles, pixels, sequence_id, scratch;
reg [31:0] cfg_op, cfg_src, cfg_dst, cfg_width, cfg_height;
reg [31:0] cfg_ss, cfg_ds, cfg_color, cfg_key, cfg_flags;
reg [8:0] cfg_cap;
// op4: cached affine ARGB sprite; inverse matrix in signed Q16.16.
// 70={textureH,textureW},74=u0,78=v0,7c=du/dx,80=dv/dx,
// 84=du/dy,88=dv/dy,8c=multiplyRGBA,90=addRGB. flags[8]=force cache reload.
reg [31:0] cfg_tex,cfg_u,cfg_v,cfg_du,cfg_dv,cfg_ru,cfg_rv,cfg_tint,cfg_add;
wire affine=(cfg_op==4);
reg signed [31:0] sample_u,sample_v,row_u,row_v;
reg [8:0] sample_received;
reg sample_partial,sample_nonzero;
// The sampler and background reader own separate row indices. A sampled
// row waits in its existing block while later rows are sampled. Publish to
// the ordered writer only when both producers have completed that block.
// Four outstanding affine background reads: there are exactly four row blocks, so four
// slots let every block's request be queued before the first returns. The pixel storage
// is the existing four 256-pixel row blocks; only the slot reference table grows.
localparam BG_SLOTS=4;
reg [BG_SLOTS-1:0] bg_occ;
reg [BG_SLOTS-1:0] bg_ar;
reg [1:0] bg_sbuf[0:BG_SLOTS-1];
reg [8:0] bg_idx[0:BG_SLOTS-1];
reg [1:0] bg_at,bg_ac,bg_rc;
wire [2:0] bg_n = bg_occ[0]+bg_occ[1]+bg_occ[2]+bg_occ[3];
wire bg_pipe = cfg_flags[11];
wire bg_can_alloc = !r_fatal && bg_found && (bg_pipe ? (bg_n<3'd4) : (bg_n==3'd0));
wire bg_drained = bg_n==3'd0;
wire [1:0] bg_ar_slot = bg_ac, bg_rx_slot = bg_rc;
wire [1:0] bg_ar_buf = bg_sbuf[bg_ac];
wire [1:0] bg_rx_buf = bg_sbuf[bg_rc];
wire [8:0] bg_rx_idx = bg_idx[bg_rc];
wire bg_ar_active = bg_occ[bg_ac] && bg_ar[bg_ac];
/* 代数比较拍平（Efinity 把小数组映成 logic memory，数组套数组读语义不保） */
wire [1:0] rc_blk = bg_sbuf[bg_rc];
wire [1:0] bgen_now = (rc_blk==2'd0)?b_gen[0]:(rc_blk==2'd1)?b_gen[1]:
                      (rc_blk==2'd2)?b_gen[2]:b_gen[3];
wire bg_rx_active = bg_occ[bg_rc] && !bg_ar[bg_rc];
reg [3:0] b_pending,b_sample_done,b_bg_request,b_bg_done;
reg [3:0] b_skip;          /* eager 透明行：等待本块 bg 读退休后释放 */
reg [3:0] b_bg_inflight;   /* 本块 bg 读在途；RLAST 清除 */
reg [1:0] b_gen  [0:3];    /* 块代数：stale RLAST 不得置新占用者的 b_bg_done */
reg [1:0] bg_gen [0:3];    /* bg 槽携带分配时的块代数 */
reg [8:0] bg_beats_s[0:3]; /* 槽位几何快照：stale 读按自己的长度/对位走 */
reg [1:0] bg_lane_s [0:3];
wire pending_rows=|b_pending;
reg bg_found;reg [1:0] bg_selected;
always @* begin
 bg_found=0;bg_selected=0;
 // Requests name disjoint row blocks; writes retain their original order.
 for(integer j=3;j>=0;j=j-1)if(b_bg_request[j])begin bg_found=1;bg_selected=j;end
end
reg b_copy[0:3];reg w_copy;
wire tex_ready,tex_error,tex_valid,tex_valid_b,tint_valid,tint_valid_b;
wire [31:0] tex_pixel,tex_pixel_b,tint_pixel,tint_pixel_b,cache_hits,cache_misses;
wire [31:0] tex_araddr;wire [7:0] tex_arlen;
wire tex_arvalid,tex_rready;
wire cache_loading=(state==CACHE_START)||(state==CACHE_WAIT);
// cfg_flags[13]: dual sampler -- two texture pixels (and two tint results)
// per clock. Grid mode stays single-issue. Odd tail of a block issues only A.
wire sample_room  = (r_index < r_beats);
wire sample_room2 = (r_index + 9'd1) < r_beats;
wire sample_feed   = (state==RUN) && (r_state==R_SAMPLE) && sample_room;
// dual_sample assigned below, after grid_mode is declared.
// Procedural keyed grid: reuse the affine coordinate accumulators and the
// texture cache's two-pixel [line, transparent] cell. Periods and half-pixel
// thresholds match rRootage BG3; each layer stays an ordinary ordered command.
wire grid_mode=cfg_add[30];
wire [21:0] grid_u=sample_u[21:0];
wire [20:0] grid_v=sample_v[20:0];
wire grid_hit=(grid_u<{6'b0,cfg_tint[15:0]}) ||
              (grid_u>=(22'd0-{6'b0,cfg_tint[15:0]})) ||
              (grid_v<{5'b0,cfg_tint[31:16]}) ||
              (grid_v>=(21'd0-{5'b0,cfg_tint[31:16]}));
wire [31:0] cache_u=grid_mode?(grid_hit?32'd0:32'h00010000):sample_u;
wire [31:0] cache_v=grid_mode?32'd0:sample_v;
// Second sample sits one source step (+du,+dv) ahead of A.
wire signed [31:0] sample_u_b = sample_u + $signed(cfg_du);
wire signed [31:0] sample_v_b = sample_v + $signed(cfg_dv);
wire grid_hit_b=(sample_u_b[21:0]<{6'b0,cfg_tint[15:0]}) ||
                (sample_u_b[21:0]>=(22'd0-{6'b0,cfg_tint[15:0]})) ||
                (sample_v_b[20:0]<{5'b0,cfg_tint[31:16]}) ||
                (sample_v_b[20:0]>=(21'd0-{5'b0,cfg_tint[31:16]}));
wire [31:0] cache_u_b = grid_mode?(grid_hit_b?32'd0:32'h00010000):sample_u_b;
wire [31:0] cache_v_b = grid_mode?32'd0:sample_v_b;
// Grid BG uses the same 2-issue path (two UV lookups per clock).
wire dual_sample = affine && cfg_flags[13];
wire sample_feed_b = sample_feed && dual_sample && sample_room2;
sprite_cache texture_cache(
 .clk(clk),.reset(reset),.start(state==CACHE_START),.force_reload(cfg_flags[8]),
 .source(cfg_src),.width(cfg_tex[6:0]),.height(cfg_tex[22:16]),
 .ready(tex_ready),.error(tex_error),.hits(cache_hits),.misses(cache_misses),
 .araddr(tex_araddr),.arlen(tex_arlen),.arvalid(tex_arvalid),.arready(m_arready),
 .rdata(m_rdata),.rresp(m_rresp),.rlast(m_rlast),.rvalid(m_rvalid&&cache_loading),.rready(tex_rready),
 .sample_valid(sample_feed),.sample_u(cache_u),.sample_v(cache_v),
 .sample_valid_b(sample_feed_b),.sample_u_b(cache_u_b),.sample_v_b(cache_v_b),
 .pixel_valid(tex_valid),.pixel(tex_pixel),
 .pixel_valid_b(tex_valid_b),.pixel_b(tex_pixel_b));
sprite_tint shade(.clk(clk),.reset(reset),.valid(tex_valid),.pixel(tex_pixel),
 .tint(grid_mode?32'hffffffff:cfg_tint),.add(grid_mode?32'd0:cfg_add),.out_valid(tint_valid),.out_pixel(tint_pixel));
sprite_tint shade_b(.clk(clk),.reset(reset),.valid(tex_valid_b),.pixel(tex_pixel_b),
 .tint(grid_mode?32'hffffffff:cfg_tint),.add(grid_mode?32'd0:cfg_add),
 .out_valid(tint_valid_b),.out_pixel(tint_pixel_b));
wire busy = state != IDLE;
wire access = psel && penable;
wire write = access && pwrite && !pslverror;
reg [31:0] source_rows, dest_rows;
reg [63:0] source_end, dest_end;
// Reserved DDR window for the engine. 640x360 ARGB frames are 0xE1000 bytes;
// FB0/FB1 at 1/2 MiB, atlas at 3 MiB, third framebuffer at 4 MiB.
/* The game center keeps two 640x360 map windows at 0x00600000/0x006E1000
   between the third framebuffer and the application image at 0x00800000.
   Widen the checked DMA aperture so ECS map scrolling can use them; the
   affine source aperture below stays separate (0x00800000..0x00CFFFFF). */
localparam DMA_BASE=32'h00100000, DMA_END=32'h00800000;
localparam TILE_BASE=32'h00600000, TILE_END=32'h00605000;
wire dimensions_ok = cfg_width>0 && cfg_width<=2048 && cfg_height>0 && cfg_height<=2048;
wire dest_ok = ((cfg_dst>=DMA_BASE && dest_end<=DMA_END)||(TILE_BUFFER&&cfg_dst>=TILE_BASE&&dest_end<=TILE_END)) && cfg_dst[1:0]==0 && cfg_ds[1:0]==0 && cfg_ds>=cfg_width*4 && cfg_ds<=65532;
wire source_ok = ((cfg_src>=DMA_BASE && source_end<=DMA_END)||(TILE_BUFFER&&cfg_src>=TILE_BASE&&source_end<=TILE_END)) && cfg_src[1:0]==0 && cfg_ss[1:0]==0 && cfg_ss>=cfg_width*4 && cfg_ss<=65532;
wire overlap = ({32'b0,cfg_src}<dest_end) && ({32'b0,cfg_dst}<source_end);
wire reads_source = (cfg_op==2) || (cfg_op==3);
wire tex_shape_ok=cfg_tex[15:0]>=1&&cfg_tex[15:0]<=64&&cfg_tex[31:16]>=1&&cfg_tex[31:16]<=64;
wire tex_source_ok=cfg_src[1:0]==0 &&
 ((cfg_src>=DMA_BASE && source_end<=DMA_END) || (cfg_src>=32'h00800000 && source_end<=32'h00d00000));

// ---- block stream: the read engine produces, the write engine consumes ----
reg [31:0] r_src, r_dst, r_src_row, r_dst_row;
reg [15:0] r_width, r_remaining, r_rows;
reg [8:0] r_beats;
reg [8:0] r_index;
reg [1:0] r_buf;
reg r_bg_phase, r_fatal;
reg [31:0] r_fatcode;
reg [31:0] rd_blocks;
reg [8:0] b_beats [0:3];
reg [31:0] b_dst [0:3];
reg [1:0] b_lane [0:3];   /* 槽 AR 起始字对位（避免 mem[addr][2:0] 双下标） */
reg b_last [0:3], b_valid [0:3], b_busy [0:3];
// {buf,index} pixel stores, split into even/odd 32-bit banks so the dual
// sampler can retire two pixels per clock (one write port per bank). Strict
// FIFO order across the 4 row-blocks is preserved: logical index i lives in
// bank i[0] at word {buf,i[8:1]}. Reads are registered (prefetch one early).
wire fg_write_a=state==RUN&&((r_state==R_SRC_RD&&m_rvalid)||(r_state==R_SAMPLE&&tint_valid));
wire fg_write_b=state==RUN&&(((r_state==R_SRC_RD)&&src_two)||((r_state==R_SAMPLE)&&tint_valid_b));
wire [8:0] fg_idx_a = affine ? sample_received        : r_index;
wire [8:0] fg_idx_b = affine ? (sample_received+9'd1) : (r_index+9'd1);
wire [31:0] fg_wdata_a = affine ? tint_pixel   : m_rdata[31:0];
wire [31:0] fg_wdata_b = affine ? tint_pixel_b : m_rdata[63:32];

// ---- write engine ----
reg [8:0] w_index;
reg [8:0] w_beats;
reg [31:0] w_dst, w_color, w_key;
reg [1:0] w_buf;
reg w_last;
// Four owned row blocks let texture/background preparation run ahead of DDR
// writes. Flag 9 restricts the ring to two blocks for an identical-image comparison.
wire [1:0] r_next=cfg_flags[9]?{1'b0,~r_buf[0]}:r_buf+2'd1;
wire [1:0] w_next=cfg_flags[9]?{1'b0,~w_buf[0]}:w_buf+2'd1;
reg [31:0] wr_blocks;
reg copy_op,write_failed;
// WRP2 (cfg_flags bit12): pipeline up to two non-fill write bursts. w_pend counts
// row blocks whose WLAST the bridge accepted (data handed off) but whose B response
// has not returned yet. The block's slot frees at WLAST (its pixels already live in
// the bridge); command completion still drains w_pend to zero, so cross-command WAR
// ordering and write-error draining remain intact. bit12=0 selects the W_WB
// interlock (one outstanding write, B gates the next block).
wire wpipe = cfg_flags[12];
reg [2:0] w_pend;
// FILL_PIPE: spare command flag15, default off. Requires existing WRP2 flag12.
// The bridge owns the entire fill at descriptor acceptance, not at narrow WLAST.
wire fill_pipe = FAST_FILL && (cfg_op==1) && wpipe && cfg_flags[15];
wire fill_accept = fill_pipe && (w_state==W_WA) && m_awready;
wire fill_retire = fill_pipe && m_bvalid && m_bready;
wire fill_bad_b = fill_retire && (m_bresp!=2'b00);
// Two explicit length registers (18 FF, no RAM). B order matches AW order.
// pixels counts only OKAY-response pixels, including OKAY drains after a fault.
reg [8:0] fill_len0, fill_len1;
reg fill_put, fill_get;

integer bi;

// Per-block burst length: capped by the 0x48 register and by the 4 KiB DDR
// boundary split. Computed from the live r_src/r_dst so every block - including
// the first one right after CHECK - honours the boundary rules.
reg [12:0] chunk;
always @* begin
 chunk = r_remaining < {7'b0,cfg_cap} ? r_remaining[12:0] : {4'b0,cfg_cap};
 if(chunk > ((13'd4096-{1'b0,r_dst[11:0]})>>2)) chunk=(13'd4096-{1'b0,r_dst[11:0]})>>2;
 if(reads_source && chunk > ((13'd4096-{1'b0,r_src[11:0]})>>2)) chunk=(13'd4096-{1'b0,r_src[11:0]})>>2;
end
wire [8:0] chunk8 = chunk[8:0];
// Same-cycle read error detection: the burst drains to m_rlast and only then
// stops, so the AXI slave is never left mid-burst with a silent master.
wire bg_err_now  = (affine ? bg_rx_active : r_state==R_BG_RD)  && m_rvalid && (m_rresp!=0 || (m_rlast != ((bg_index+(bg_two?9'd1:9'd0))==(affine?bg_beats_s[bg_rc]:r_beats)-9'd1)));
wire src_err_now = (r_state==R_SRC_RD) && m_rvalid && (m_rresp!=0 || (m_rlast != (r_index+(src_two?9'd1:9'd0)==r_beats-9'd1)));

assign pready=1'b1;
// Configuration writes while busy and unaligned accesses are rejected.
assign pslverror=access && ((paddr[1:0]!=0) || (pwrite && busy && paddr!=16'h3c));
assign irq=done;
assign m_awaddr=w_dst;
assign m_awlen=w_beats[7:0]-8'd1;   // cap<=256 keeps beats 1..256 -> len 0..255
assign m_arlen=cache_loading?tex_arlen:(affine?b_beats[bg_ar_buf][7:0]:r_beats[7:0])-8'd1;
assign m_awvalid=(w_state==W_WA);
// The background phase reads dst, the foreground phase reads src; both stay
// stable for a whole burst, so the single read port serves a blend as two
// sequential bursts with one stable address per burst.
assign m_araddr=cache_loading?tex_araddr:(affine?b_dst[bg_ar_buf]:(r_bg_phase?r_dst:r_src));
assign m_arvalid=cache_loading?tex_arvalid:(affine ? bg_ar_active : ((r_state==R_BG_AR)||(r_state==R_SRC_AR)));
// bit12=0: B is sampled only in W_WB. WRP2: accept a returning B at any point in RUN
// (the bridge's single B register then hands each response straight through), and a
// standalone block below tracks/drains w_pend. Solid fill still uses W_WB below.
assign m_bready= wpipe ? (state==RUN) : (w_state==W_WB);
assign m_rready=cache_loading?tex_rready:(affine ? bg_rx_active : ((r_state==R_BG_RD)||(r_state==R_SRC_RD)));
wire [8:0] bg_index=affine?bg_rx_idx:r_index;
wire bg_write=state==RUN&&m_rvalid&&(affine?bg_rx_active:r_state==R_BG_RD);
// 2px/拍读（与桥对称）：m_rdata[31:0]=第 i 字、[63:32]=第 i+1 字；跨 128 位行
// （起始字对位+字对位)&3==3 或 burst 末字时单字拍。拍宽由地址推导，无新握手。
wire [1:0] bg_lane0 = (affine?bg_lane_s[bg_rc]:r_dst[3:2]) + bg_index[1:0];
wire [8:0] bg_beats = affine ? bg_beats_s[bg_rc] : r_beats;
wire bg_two = bg_write && (bg_lane0!=2'd3) && (bg_index+9'd1 < bg_beats);
wire [1:0] src_lane0 = r_src[3:2] + r_index[1:0];
wire src_two = (r_state==R_SRC_RD) && m_rvalid && (src_lane0!=2'd3) && (r_index+9'd1 < r_beats);
// bg_index already exists above (affine?bg_rx_idx:r_index)
wire [8:0] bg_address={affine?bg_rx_buf:r_buf,bg_index[7:1]};


// ---- pixel operator: the single source of truth for per-pixel math ----
// Solid fill bypasses the pipeline entirely: it has no reads to overlap and no
// key to apply, so the operator's drain bubbles would only slow the clear.
wire solid_op = (cfg_op==1);
// Optional private descriptor sideband to the 128-bit bridge. A solid burst
// carries its color and length on AW; the bridge generates all wide W beats.
assign m_fill=FAST_FILL&&solid_op;
assign m_fill_color=w_color;
// add[31] selects rRootage's rounded blend family; add[26:24] is 3..6.
// The low RGB bytes retain Kit's additive tint semantics.
wire [2:0] op_sel = (cfg_op==1) ? 3'd0 : ((cfg_op==2)||(affine&&w_copy)) ? 3'd1 :
                    (affine&&cfg_add[31]) ? cfg_add[26:24] : 3'd2;
// Prefetch: IP read is registered, so present the address of the pixel that
// must appear on op_src/op_dst next cycle. W_WA primes index 0; each accepted
// beat primes index+1. Backpressure holds the current address.
wire op_in_valid = (w_state==W_WD) && !solid_op && (w_index < w_beats);
wire consuming = op_in_valid && op_in_ready;
wire pair_last0 = (w_index==w_beats-9'd1);
wire pair_last1 = (w_index+9'd1==w_beats-9'd1);
wire pair_en1   = (w_index+9'd1) < w_beats;
// Pair step: a dual-pixel consume advances +2; the odd tail advances +1.
wire [8:0] pref_idx = (w_state==W_WA) ? 9'd0 :
                      consuming      ? (pair_en1 ? (w_index + 9'd2) : (w_index + 9'd1)) : w_index;
wire [8:0] src_idx = {w_buf, pref_idx[7:1]};
wire pref_re = (w_state==W_WA) || (w_state==W_WD && !solid_op);
reg pref_bank_q;
always @(posedge clk) if(pref_re) pref_bank_q <= pref_idx[0];
wire [31:0] fg_e_q,fg_o_q,bg_e_q,bg_o_q;
wire fg_we_e = fg_write_a && !fg_idx_a[0] || fg_write_b && !fg_idx_b[0];
wire fg_we_o = fg_write_a &&  fg_idx_a[0] || fg_write_b &&  fg_idx_b[0];
wire [8:0] bg_i0 = bg_index, bg_i1 = bg_index + 9'd1;
wire bg_w0 = bg_write, bg_w1 = bg_two;
wire bg_we_e = (bg_w0 && !bg_i0[0]) || (bg_w1 && !bg_i1[0]);
wire bg_we_o = (bg_w0 &&  bg_i0[0]) || (bg_w1 &&  bg_i1[0]);
wire [8:0] bg_buf = affine ? {7'b0,bg_rx_buf} : {7'b0,r_buf};
wire [8:0] bg_addr_e = (bg_w0 && !bg_i0[0]) ? {bg_buf[1:0],bg_i0[7:1]} : {bg_buf[1:0],bg_i1[7:1]};
wire [8:0] bg_addr_o = (bg_w0 &&  bg_i0[0]) ? {bg_buf[1:0],bg_i0[7:1]} : {bg_buf[1:0],bg_i1[7:1]};
wire [31:0] bg_data_e = (bg_w0 && !bg_i0[0]) ? m_rdata[31:0] : m_rdata[63:32];
wire [31:0] bg_data_o = (bg_w0 &&  bg_i0[0]) ? m_rdata[31:0] : m_rdata[63:32];
wire [8:0] fg_addr_e = (fg_write_b && !fg_idx_b[0]) ?
                       {r_buf,fg_idx_b[7:1]} : {r_buf,fg_idx_a[7:1]};
wire [8:0] fg_addr_o = (fg_write_b &&  fg_idx_b[0]) ?
                       {r_buf,fg_idx_b[7:1]} : {r_buf,fg_idx_a[7:1]};
wire [31:0] fg_data_e = (fg_write_b && !fg_idx_b[0]) ? fg_wdata_b : fg_wdata_a;
wire [31:0] fg_data_o = (fg_write_b &&  fg_idx_b[0]) ? fg_wdata_b : fg_wdata_a;
blit_bram_sdp #(.WIDTH(32),.AW(9),.COLW(16)) u_fg_even(
 .clk(clk),.rclk(clk),
 .we(fg_we_e),.we_byte(4'hf),.waddr(fg_addr_e),.wdata(fg_data_e),
 .re(pref_re),.raddr(src_idx),.rdata(fg_e_q)
);
blit_bram_sdp #(.WIDTH(32),.AW(9),.COLW(16)) u_fg_odd(
 .clk(clk),.rclk(clk),
 .we(fg_we_o),.we_byte(4'hf),.waddr(fg_addr_o),.wdata(fg_data_o),
 .re(pref_re),.raddr(src_idx),.rdata(fg_o_q)
);
blit_bram_sdp #(.WIDTH(32),.AW(9),.COLW(16)) u_bg_even(
 .clk(clk),.rclk(clk),
 .we(bg_we_e),.we_byte(4'hf),.waddr(bg_addr_e),.wdata(bg_data_e),
 .re(pref_re),.raddr(src_idx),.rdata(bg_e_q)
);
blit_bram_sdp #(.WIDTH(32),.AW(9),.COLW(16)) u_bg_odd(
 .clk(clk),.rclk(clk),
 .we(bg_we_o),.we_byte(4'hf),.waddr(bg_addr_o),.wdata(bg_data_o),
 .re(pref_re),.raddr(src_idx),.rdata(bg_o_q)
);
wire [31:0] fg_e = fg_e_q, fg_o = fg_o_q;
wire [31:0] bg_e = bg_e_q, bg_o = bg_o_q;
wire [31:0] op_src0 = (cfg_op==1) ? 32'b0 : fg_e;
wire [31:0] op_dst0 = ((cfg_op==3)||(affine&&!w_copy)) ? bg_e : 32'b0;
wire [31:0] op_src1 = (cfg_op==1) ? 32'b0 : fg_o;
wire [31:0] op_dst1 = ((cfg_op==3)||(affine&&!w_copy)) ? bg_o : 32'b0;
wire op_in_ready, op_out_valid, op_out_en1, op_out_last;
wire [63:0] op_out_pixel;
wire [7:0]  op_out_write;
pixel_pair u_pixel_pair(
 .clk(clk), .reset(reset),
 .in_valid(op_in_valid), .in_last0(pair_last0), .in_last1(pair_last1), .en1(pair_en1),
 .op(op_sel), .key_en(cfg_flags[0]), .alpha_key(affine),
 .src0(op_src0), .dst0(op_dst0), .src1(op_src1), .dst1(op_dst1),
 .solid_pixel(w_color), .key_color(w_key),
 .in_ready(op_in_ready),
 .out_valid(op_out_valid), .out_last(op_out_last), .out_pixel(op_out_pixel),
 .out_write(op_out_write), .out_en1(op_out_en1), .out_ready(m_wready)
);
wire bypass_feed = solid_op && (w_state==W_WD) && (w_index < w_beats);
// Final output beat is the last pair (two left) or the odd tail (one left).
wire bypass_last = bypass_feed && (pair_last0 || pair_last1);
assign m_wvalid= solid_op ? bypass_feed : op_out_valid;
wire [63:0] wr_pixel = solid_op ? {w_color,w_color} : op_out_pixel;
// Solid bypass is also pair-stepped: 2px beat when pair_en1, else odd tail.
wire [7:0]  wr_en    = solid_op ? (pair_en1 ? 8'hff : 8'h0f) : op_out_write;
wire        w_beat   = m_wvalid && m_wready;
assign perf_events[0]=busy;
assign perf_events[1]=state==RUN&&r_state==R_SAMPLE&&sample_received<r_beats;
assign perf_events[2]=cache_loading;
assign perf_events[3]=m_rready&&!m_rvalid;
assign perf_events[4]=m_rready&&m_rvalid;
assign perf_events[5]=m_arvalid&&!m_arready;
assign perf_events[6]=m_wvalid&&!m_wready;
assign perf_events[7]=w_beat;
assign perf_events[8]=w_state==W_WB&&!m_bvalid&&busy;
assign perf_events[9]=m_awvalid&&!m_awready;
assign perf_events[10]=state==RUN&&r_state==R_IDLE&&(b_valid[r_buf]||b_busy[r_buf]||b_pending[r_buf]);
assign perf_events[11]=sample_feed;
assign perf_events[12]=m_arvalid&&m_arready;
assign perf_events[13]=m_awvalid&&m_awready;
assign m_wdata = wr_pixel;
assign m_wstrb = wr_en;
assign m_wlast = solid_op ? bypass_last  : (op_out_valid && op_out_last);
wire w_wd_last = (w_state==W_WD) && (solid_op ? (bypass_last && m_wready)
                                             : (op_out_valid && m_wready && op_out_last));

always @* begin
 case(paddr)
  16'h00: prdata=32'h424c5431; // BLT1
  16'h04: prdata={28'b0,ddr_ready,error,done,busy};
  16'h0c: prdata=cfg_op;
  16'h10: prdata=cfg_src;
  16'h14: prdata=cfg_dst;
  16'h18: prdata=cfg_width;
  16'h1c: prdata=cfg_height;
  16'h20: prdata=cfg_ss;
  16'h24: prdata=cfg_ds;
  16'h28: prdata=cfg_color;
  16'h2c: prdata=cycles;
  16'h30: prdata=pixels;
  16'h34: prdata=error_code;
  16'h38: prdata=sequence_id;
  16'h3c: prdata=scratch;
  16'h40: prdata=cfg_key;
  16'h44: prdata=cfg_flags;
  16'h48: prdata={23'b0,cfg_cap};
  16'h4c: prdata=32'h41464631; // AFF1
  16'ha0: prdata=32'h42475031; // BGP1: independent row sampler/background reader
  16'ha4: prdata=TILE_BUFFER?32'h54494c31:0; // TIL1: private 640 x 8 ARGB render target
  16'ha8: prdata=32'h52445032; // RDP2: two outstanding affine background reads (4-byte aligned)
 16'hac: prdata=32'h57525032; // WRP2: two outstanding write bursts (4-byte aligned)
  16'h70:prdata=cfg_tex;16'h74:prdata=cfg_u;16'h78:prdata=cfg_v;
  16'h7c:prdata=cfg_du;16'h80:prdata=cfg_dv;16'h84:prdata=cfg_ru;
  16'h88:prdata=cfg_rv;16'h8c:prdata=cfg_tint;16'h90:prdata=cfg_add;
  16'h94:prdata=cache_hits;16'h98:prdata=cache_misses;16'h9c:prdata=32'h50495034;
  16'hc4: prdata=32'h46575032; // FWP2: optional flag15 fill descriptor credits
  16'hfc: prdata=32'h52524231; // RRB1: rounded blend/add/mod/max and periodic grid
  default: prdata=0;
 endcase
end
always @(posedge clk) begin
 if(reset) begin
  state<=IDLE; r_state<=R_IDLE; w_state<=W_IDLE;
  done<=0; error<=0; error_code<=0; cycles<=0; pixels<=0; sequence_id<=0; scratch<=0;
  cfg_op<=0; cfg_src<=0; cfg_dst<=0; cfg_width<=0; cfg_height<=0; cfg_ss<=0; cfg_ds<=0;
  cfg_tex<=0;cfg_u<=0;cfg_v<=0;cfg_du<=0;cfg_dv<=0;cfg_ru<=0;cfg_rv<=0;cfg_tint<=32'hffffffff;cfg_add<=0;
  bg_occ<=0;bg_ar<=0;bg_at<=0;bg_ac<=0;bg_rc<=0;
  b_pending<=0;b_sample_done<=0;b_bg_request<=0;b_bg_done<=0;b_skip<=0;b_bg_inflight<=0;
  sample_u<=0;sample_v<=0;row_u<=0;row_v<=0;sample_received<=0;sample_partial<=0;sample_nonzero<=0;w_copy<=0;
  cfg_color<=0; cfg_key<=0; cfg_flags<=0; cfg_cap<=9'd32;
  r_src<=0; r_dst<=0; r_src_row<=0; r_dst_row<=0; r_width<=0; r_remaining<=0; r_rows<=0;
  r_beats<=0; r_index<=0; r_buf<=0; r_bg_phase<=0; r_fatal<=0; r_fatcode<=0; rd_blocks<=0;
  w_index<=0; w_beats<=0; w_dst<=0; w_color<=0; w_key<=0; w_buf<=0; w_last<=0; wr_blocks<=0;
  w_pend<=0;
  fill_len0<=0;fill_len1<=0;fill_put<=0;fill_get<=0;
  copy_op<=0;write_failed<=0;
  source_rows<=0; dest_rows<=0; source_end<=0; dest_end<=0;
  for(bi=0;bi<4;bi=bi+1) begin b_copy[bi]<=0; b_beats[bi]<=0; b_dst[bi]<=0; b_last[bi]<=0; b_valid[bi]<=0; b_busy[bi]<=0; b_skip[bi]<=0; b_bg_inflight[bi]<=0; b_gen[bi]<=0; bg_gen[bi]<=0; bg_beats_s[bi]<=0; bg_lane_s[bi]<=0; end
 end else begin
  if(busy) cycles<=cycles+1;
  if(write) begin
   case(paddr)
    16'h70:cfg_tex<=pwdata;16'h74:cfg_u<=pwdata;16'h78:cfg_v<=pwdata;
    16'h7c:cfg_du<=pwdata;16'h80:cfg_dv<=pwdata;16'h84:cfg_ru<=pwdata;
    16'h88:cfg_rv<=pwdata;16'h8c:cfg_tint<=pwdata;16'h90:cfg_add<=pwdata;
    16'h0c: cfg_op<=pwdata;
    16'h10: cfg_src<=pwdata;
    16'h14: cfg_dst<=pwdata;
    16'h18: cfg_width<=pwdata;
    16'h1c: cfg_height<=pwdata;
    16'h20: cfg_ss<=pwdata;
    16'h24: cfg_ds<=pwdata;
    16'h28: cfg_color<=pwdata;
    16'h40: cfg_key<=pwdata;
    16'h44: cfg_flags<=pwdata;
    16'h48: cfg_cap<= (pwdata[8:0]==9'd0) ? 9'd32 : ((pwdata[8:0]>9'd256) ? 9'd256 : pwdata[8:0]);
    16'h3c: scratch<=pwdata;
    16'h08: begin
     if(pwdata[1]) begin done<=0; error<=0; error_code<=0; end
     if(pwdata[0]) begin
      done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
      sequence_id<=sequence_id+1;
      state<=CHECK_MUL;
     end
    end
   endcase
  end
  case(state)
   CHECK_MUL: begin
    // (height-1)*stride overflows 16 bits for tall rectangles (479*2560), which would
    // truncate dest_end and let an out-of-range rectangle slip past the bounds check.
    source_rows<=affine?({16'b0,cfg_tex[15:0]}*{16'b0,cfg_tex[31:16]}*4):(cfg_height-32'd1)*cfg_ss;
    dest_rows<=(cfg_height-32'd1)*cfg_ds;
    state<=CHECK_ADD;
   end
   CHECK_ADD: begin
    source_end<={32'b0,cfg_src}+{32'b0,source_rows}+(affine?64'b0:{32'b0,cfg_width}*4);
    dest_end<={32'b0,cfg_dst}+{32'b0,dest_rows}+{32'b0,cfg_width}*4;
    state<=CHECK;
   end
   CHECK: begin
    if(!ddr_ready || !dimensions_ok || !dest_ok || (cfg_op<1 || cfg_op>4) ||
       ((cfg_op==2 || cfg_op==3) && (!source_ok || overlap)) ||
       (affine && (!tex_shape_ok || !tex_source_ok || overlap))) begin
     done<=1; error<=1; error_code<=1; state<=IDLE;
    end else begin
     copy_op<=(cfg_op==2);write_failed<=0;
     r_src<=cfg_src; r_dst<=cfg_dst; r_src_row<=cfg_src; r_dst_row<=cfg_dst;
     r_width<=cfg_width[15:0]; r_remaining<=cfg_width[15:0]; r_rows<=cfg_height[15:0];
     r_index<=0; r_buf<=0; r_bg_phase<=0; r_fatal<=0; r_fatcode<=0; rd_blocks<=0;
     r_state<=R_IDLE;
     w_index<=0; w_beats<=0; w_dst<=0; w_color<=cfg_color; w_key<=cfg_key;
     w_buf<=0; w_last<=0; wr_blocks<=0; w_pend<=0;
     fill_put<=0;fill_get<=0;
     w_state<=W_IDLE;
     for(bi=0;bi<4;bi=bi+1) begin b_valid[bi]<=0; b_busy[bi]<=0; b_skip[bi]<=0; b_bg_inflight[bi]<=0; b_gen[bi]<=0; bg_gen[bi]<=0; bg_beats_s[bi]<=0; bg_lane_s[bi]<=0; end
     bg_occ<=0;bg_ar<=0;bg_at<=0;bg_ac<=0;bg_rc<=0;b_pending<=0;b_sample_done<=0;b_bg_request<=0;b_bg_done<=0;b_skip<=0;b_bg_inflight<=0;
     sample_u<=cfg_u;sample_v<=cfg_v;row_u<=cfg_u;row_v<=cfg_v;
     state<=affine?CACHE_START:RUN;
    end
   end
   CACHE_START:state<=CACHE_WAIT;
   CACHE_WAIT:if(tex_ready)begin
    if(tex_error)begin done<=1;error<=1;error_code<=5;state<=IDLE;end
    else state<=RUN;
   end
   RUN: begin
    if(affine)begin
     // Each row remains owned during sampling, queued/active DDR read, and
     // writing. No allocation or write can overwrite either producer.
     for(bi=0;bi<4;bi=bi+1)begin
      if(r_fatal)begin b_pending[bi]<=0;b_bg_request[bi]<=0;b_skip[bi]<=0;end
      else if(b_pending[bi]&&b_sample_done[bi]&&(b_copy[bi]||b_bg_done[bi]))begin
       b_valid[bi]<=1;b_pending[bi]<=0;
      end
     end
     // --- two-slot FIFO background reader (see bg_* declarations above) ---
     // allocate a requesting row block into the alloc cursor's slot
     if(bg_can_alloc)begin
      bg_sbuf[bg_at]<=bg_selected;bg_idx[bg_at]<=9'd0;bg_occ[bg_at]<=1'b1;bg_ar[bg_at]<=1'b1;
      b_bg_inflight[bg_selected]<=1'b1;
      b_bg_request[bg_selected]<=0; bg_at<=bg_at+2'd1;
     end
     // AR accepted -> that slot enters RD and the AR cursor advances
     if(bg_ar_active && m_arready)begin
       bg_ar[bg_ac]<=1'b0; bg_gen[bg_ac]<=b_gen[bg_ar_buf];
       bg_beats_s[bg_ac]<=b_beats[bg_ar_buf]; bg_lane_s[bg_ac]<=b_lane[bg_ar_buf];
       bg_ac<=bg_ac+2'd1;
      end
     // R beats fill the receive cursor's slot; RLAST retires it in order
     if(bg_rx_active && m_rvalid)begin
      if(bg_err_now)begin r_fatal<=1;r_fatcode<=4;end
      if(m_rlast)begin if(bg_gen[bg_rc]==bgen_now)b_bg_done[bg_sbuf[bg_rc]]<=1;b_bg_inflight[bg_sbuf[bg_rc]]<=1'b0;bg_occ[bg_rc]<=1'b0;bg_rc<=bg_rc+2'd1;end
      else if(bg_idx[bg_rc]+(bg_two?9'd2:9'd1)<9'd255)bg_idx[bg_rc]<=bg_idx[bg_rc]+(bg_two?9'd2:9'd1);
     end
    end
    // ---------------- read engine ----------------
    case(r_state)
     R_IDLE: if(r_fatal)r_state<=R_DONE;else if(!b_valid[r_buf] && !b_busy[r_buf] && !b_pending[r_buf]) begin
      r_beats<=chunk8;
      if(cfg_op==1) begin
       // Solid fill reads nothing: publish the block straight away.
       b_beats[r_buf]<=chunk8; b_dst[r_buf]<=r_dst; b_lane[r_buf]<=r_dst[3:2];
       b_last[r_buf]<=((r_remaining<={7'b0,chunk8}) && (r_rows==16'd1));
       b_valid[r_buf]<=1'b1; rd_blocks<=rd_blocks+1;
       if(r_remaining<={7'b0,chunk8}) begin
        if(r_rows==16'd1) r_state<=R_DONE;
        else begin
         r_rows<=r_rows-1; r_remaining<=r_width;
         r_src_row<=r_src_row+cfg_ss; r_dst_row<=r_dst_row+cfg_ds;
         r_src<=r_src_row+cfg_ss; r_dst<=r_dst_row+cfg_ds;
         r_buf<=r_next;
        end
       end else begin
        r_remaining<=r_remaining-{7'b0,chunk8};
        r_src<=r_src+{21'b0,chunk8,2'b00}; r_dst<=r_dst+{21'b0,chunk8,2'b00};
        r_buf<=r_next;
       end
      end
      else if(affine)begin
       /* flag14=bg eager：行分配时即发 bg 读，与本行采样并行。flag14=0 时，
        * 只有采样遇到半透明像素才发 AR。eager 模式下每行等待自己的 bg 读
        * 退休后释放块，避免在读在途时复用块。 */
       b_pending[r_buf]<=1;b_sample_done[r_buf]<=0;b_bg_done[r_buf]<=0;
       b_gen[r_buf]<=b_gen[r_buf]+2'd1; b_bg_request[r_buf]<=cfg_flags[14];
       b_beats[r_buf]<=chunk8;b_dst[r_buf]<=r_dst; b_lane[r_buf]<=r_dst[3:2];
       r_index<=0;sample_received<=0;sample_partial<=0;sample_nonzero<=0;r_state<=R_SAMPLE;
      end
      else if(cfg_op==2) r_state<=R_SRC_AR;
      else begin r_bg_phase<=1'b1; r_state<=R_BG_AR; end
     end
     R_BG_AR: if(m_arready) begin r_index<=0; r_state<=R_BG_RD; end
     R_BG_RD: if(m_rvalid) begin
      if(bg_err_now) begin r_fatal<=1; r_fatcode<=32'd4; end
      if(m_rlast) begin
       r_index<=0; r_bg_phase<=1'b0;
       r_state<= (r_fatal || bg_err_now) ? R_DONE : (affine?R_PUBLISH:R_SRC_AR);
      end else if(r_index<255) r_index<=r_index+(bg_two?9'd2:9'd1);
     end
     R_SRC_AR: if(m_arready) begin r_index<=0; r_state<=R_SRC_RD; end
     R_SRC_RD: if(m_rvalid) begin

      if(src_err_now) begin r_fatal<=1; r_fatcode<=32'd2; end
      if(m_rlast) begin
       r_index<=0;
       r_state<= (r_fatal || src_err_now) ? R_DONE : R_PUBLISH;
      end else if(r_index<255) r_index<=r_index+(src_two?9'd2:9'd1);
     end
     R_SAMPLE:begin
      if(sample_feed)begin
       if(sample_feed_b)begin
        r_index<=r_index+2'd2;
        sample_u<=sample_u+$signed(cfg_du)+$signed(cfg_du);
        sample_v<=sample_v+$signed(cfg_dv)+$signed(cfg_dv);
       end else begin
        r_index<=r_index+1'b1;
        sample_u<=sample_u+$signed(cfg_du);
        sample_v<=sample_v+$signed(cfg_dv);
       end
      end
      if(tint_valid)begin
       sample_received<=sample_received+(tint_valid_b?2'd2:2'd1);
       if(tint_pixel[31:24]!=0)sample_nonzero<=1;
       if(tint_pixel[31:24]!=0 && (tint_pixel[31:24]!=255 || (cfg_add[31] && cfg_add[26:24]>=4)))begin
        sample_partial<=1;
        if(!sample_partial&&!r_fatal&&!cfg_flags[14])b_bg_request[r_buf]<=1;  /* eager 已在 alloc 请求，勿重复发读 */
       end
      end
      if(tint_valid_b)begin
       if(tint_pixel_b[31:24]!=0)sample_nonzero<=1;
       if(tint_pixel_b[31:24]!=0 && (tint_pixel_b[31:24]!=255 || (cfg_add[31] && cfg_add[26:24]>=4)))begin
        sample_partial<=1;
        if(!sample_partial&&!r_fatal&&!cfg_flags[14])b_bg_request[r_buf]<=1;  /* eager 已在 alloc 请求，勿重复发读 */
       end
      end
      // Flag 10 holds the sampler for an identical-pixel serial comparison.
      // Normal operation prepares later rows while DDR fills earlier ones.
      if(sample_received==r_beats)begin
       if(r_fatal)r_state<=R_DONE;
       else if(!cfg_flags[10]||!sample_partial||b_bg_done[r_buf])r_state<=R_PUBLISH;
      end
     end
     R_PUBLISH: if(r_fatal)r_state<=R_DONE;else begin
      // Binary-alpha rows need no destination read. Entirely transparent rows
      // issue neither a read nor a write, while preserving ordered completion.
      if(!affine||sample_nonzero)begin
       b_beats[r_buf]<=r_beats; b_dst[r_buf]<=r_dst; b_lane[r_buf]<=r_dst[3:2];b_copy[r_buf]<=affine&&!sample_partial;
       b_last[r_buf]<=((r_remaining<={7'b0,r_beats}) && (r_rows==16'd1));
       if(affine)b_sample_done[r_buf]<=1;else b_valid[r_buf]<=1'b1;
       rd_blocks<=rd_blocks+1;r_buf<=r_next;
      end else b_pending[r_buf]<=0;
      if(r_remaining<={7'b0,r_beats}) begin
       if(r_rows==16'd1) r_state<=R_DONE;
       else begin
        r_rows<=r_rows-1; r_remaining<=r_width;
        r_src_row<=r_src_row+cfg_ss; r_dst_row<=r_dst_row+cfg_ds;
        r_src<=r_src_row+cfg_ss; r_dst<=r_dst_row+cfg_ds;
        row_u<=row_u+$signed(cfg_ru);row_v<=row_v+$signed(cfg_rv);
        sample_u<=row_u+$signed(cfg_ru);sample_v<=row_v+$signed(cfg_rv);
        r_state<=R_IDLE;
       end
      end else begin
       r_remaining<=r_remaining-{7'b0,r_beats};
       r_src<=r_src+{21'b0,r_beats,2'b00}; r_dst<=r_dst+{21'b0,r_beats,2'b00};
       r_state<=R_IDLE;
      end
     end
     R_DONE: ; // nothing left to read
     default: r_state<=R_IDLE;
    endcase

    // ---------------- write engine (independent, overlaps reads) ----------------
    case(w_state)
     W_IDLE: if(r_fatal || fill_bad_b)begin
      for(bi=0;bi<4;bi=bi+1)b_valid[bi]<=0;
     end else if(b_valid[w_buf] && (!wpipe || w_pend<3'd2)) begin
      b_valid[w_buf]<=1'b0; b_busy[w_buf]<=1'b1;
      w_copy<=b_copy[w_buf]; w_beats<=b_beats[w_buf]; w_dst<=b_dst[w_buf]; w_last<=b_last[w_buf];
      w_index<=0; w_state<=W_WA;
     end
     W_WA: if(m_awready) begin
      w_index<=0;
      if(fill_pipe)begin
       // AW VALID already belongs to this transaction: even a simultaneous bad
       // prior B must not retract it. Account it, then drain without new work.
       b_busy[w_buf]<=1'b0;wr_blocks<=wr_blocks+1'b1;
       w_buf<=w_next;w_state<=W_IDLE;
      end else w_state<=m_fill?W_WB:W_WD;
     end
     W_WD: begin
      if(solid_op) begin
       if(bypass_feed && m_wready) w_index<=pair_en1?(w_index+9'd2):(w_index+9'd1);
       if(bypass_last && m_wready) begin
        if(wpipe) begin
         // Hand the block to the bridge at WLAST; w_pend++ is applied by the single
         // retirement assignment below (avoids an NBA clash with a retiring B).
         b_busy[w_buf]<=1'b0; wr_blocks<=wr_blocks+1'b1;
         pixels<=pixels+w_beats; w_buf<=w_next; w_index<=0; w_state<=W_IDLE;
        end else w_state<=W_WB;
       end
      end else begin
       if(op_in_valid && op_in_ready) w_index<=pair_en1?(w_index+9'd2):(w_index+9'd1);
       if(op_out_valid && m_wready && op_out_last) begin
        if(wpipe) begin
         // Data already lives in the bridge packing store; free the row slot now.
         // w_pend++ is applied by the single retirement assignment below.
         b_busy[w_buf]<=1'b0; wr_blocks<=wr_blocks+1'b1;
         pixels<=pixels+w_beats; w_buf<=w_next; w_index<=0; w_state<=W_IDLE;
        end else w_state<=W_WB;
       end
      end
     end
     W_WB: if(m_bvalid) begin
      b_busy[w_buf]<=1'b0;
      if(m_bresp!=0) begin
       // No new writes after a failed response. Keep busy until the parallel
       // read/sampler drains; otherwise the next command could steal its data.
       write_failed<=1;r_fatal<=1;r_fatcode<=3;w_state<=W_IDLE;w_buf<=w_next;
      end else begin
       pixels<=pixels+w_beats; wr_blocks<=wr_blocks+1;
       if(w_last&&!r_fatal) begin state<=IDLE; done<=1; end
       else if(b_valid[w_next]&&!r_fatal) begin
        // fast-chain: the next block is already published, so take it without
        // the W_IDLE detour - the address beat goes out one cycle later.
        b_valid[w_next]<=1'b0; b_busy[w_next]<=1'b1;
        w_copy<=b_copy[w_next]; w_beats<=b_beats[w_next]; w_dst<=b_dst[w_next]; w_last<=b_last[w_next];
        w_buf<=w_next; w_index<=0; w_state<=W_WA;
       end else begin
        w_buf<=w_next; w_state<=W_IDLE;
       end
      end
     end
     default: w_state<=W_IDLE;
    endcase

    // WRP2: single in-flight write accounting. A non-fill block handed off at the
    // accepted final W beat (w_wd_last) adds one credit; a retired B (fills excluded,
    // they complete in W_WB) removes one. ++ and -- are merged into ONE assignment
    // because they can coincide on the same clock (final W of this block while a prior
    // block's B returns); two separate NBAs would let the later statement win and
    // silently lose a credit. A bad B latches the write fault; completion below still
    // drains every outstanding burst, preserving write-error drain and command WAR.
    if(fill_pipe)begin
      w_pend<=w_pend + (fill_accept?3'd1:3'd0) - (fill_retire?3'd1:3'd0);
      if(fill_accept)begin
       if(fill_put)fill_len1<=w_beats;else fill_len0<=w_beats;
       fill_put<=~fill_put;
      end
      if(fill_retire)begin
       fill_get<=~fill_get;
       if(m_bresp==2'b00)pixels<=pixels+(fill_get?fill_len1:fill_len0);
      end
    end else if(wpipe)
      w_pend<=w_pend + (w_wd_last ? 3'd1 : 3'd0)
                    - ((w_state!=W_WB && m_bvalid && m_bready) ? 3'd1 : 3'd0);
    if(wpipe && w_state!=W_WB && m_bvalid && m_bready && m_bresp!=2'b00)
      begin write_failed<=1'b1; r_fatal<=1'b1; r_fatcode<=32'd3; end

    if(affine && bg_drained && !pending_rows && r_state==R_DONE && w_state==W_IDLE && rd_blocks==wr_blocks &&
       (!wpipe || w_pend==3'd0) &&
       !b_busy[0]&&!b_busy[1]&&!b_busy[2]&&!b_busy[3]&&!b_valid[0]&&!b_valid[1]&&!b_valid[2]&&!b_valid[3])begin state<=IDLE;done<=1;if(r_fatal)begin error<=1;error_code<=write_failed?32'd3:r_fatcode;end end
    // WRP2 non-affine commands (terrain COPY, HUD blits) no longer finish from W_WB;
    // complete once reads are done, every block is handed off (rd==wr) and all B
    // responses have drained. wpipe=0 selects the W_WB completion path instead.
    if(wpipe && !affine && r_state==R_DONE && w_state==W_IDLE && rd_blocks==wr_blocks && w_pend==3'd0 &&
       !b_busy[0]&&!b_busy[1]&&!b_busy[2]&&!b_busy[3]&&!b_valid[0]&&!b_valid[1]&&!b_valid[2]&&!b_valid[3])
      begin state<=IDLE;done<=1;if(r_fatal)begin error<=1;error_code<=write_failed?32'd3:r_fatcode;end end
    // A read failure means the blit result is wrong: drain whatever burst the
    // write engine is on, then exit with the read error code.
    if(r_fatal && (!affine||(bg_drained&&!pending_rows)) && r_state==R_DONE && (w_state==W_IDLE) && (!wpipe||w_pend==3'd0) && !b_busy[0] && !b_busy[1] && !b_busy[2] && !b_busy[3] && !b_valid[0] && !b_valid[1] && !b_valid[2] && !b_valid[3]) begin
     state<=IDLE; done<=1; error<=1; error_code<=write_failed?32'd3:r_fatcode;
    end
   end
   IDLE: ; // start writes land here via the register-write case above
   default: state<=IDLE;
  endcase
 end
end
endmodule
