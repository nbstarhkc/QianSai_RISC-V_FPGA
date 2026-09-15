// blit_dma v2: command-driven 2D blit engine, superset of blit_dma v1.
//
// Rect ops (1..6) reuse the v1 two-block-buffer streaming path with the wider
// pixel_operator_v2 op set (solid / copy / color-key / src-over / additive /
// modulate). Ops 4..6 read the block's real destination pixels.
//
// New in v2:
//   op 7 "affine": the source rect (<=64x64) is staged into block RAM, then the
//     destination bounding box is rendered chunk-by-chunk (32/64/128 px) with an
//     incremental s16.16 transform: row start u0+m01*y, per pixel u+=m00,
//     v+=m10. Pixels whose source coordinate falls outside the staged rect feed
//     alpha 0 into the operator, so every supported affine op (3=blend, 4=add,
//     5=mod) drops them via its own alpha gate - no extra write-strobe plumbing.
//   Descriptor queue: firmware writes 80-byte descriptors into DDR, rings a
//     doorbell (desc_count), and the engine fetches and executes them
//     back-to-back over the same AXI read channel (used only while idle).
//
// Register map (superset of v1, ID "BLT2"):
//   00 id  04 status{busy,done,error,ddr_ready}  08 control{bit0 start, bit1 clear, bit2 queue_go}
//   0c op  10 src  14 dst  18 w  1c h  20 ss  24 ds  28 color  2c cycles  30 pixels
//   34 error_code  38 sequence  3c scratch  40 key  44 alpha
//   48 m00 4c m01 50 m10 54 m11 (s16.16)  58 u0 5c v0 (s16.16)
//   60 sw 64 sh (staged source rect)  68 afop (op7's pixel op: 3=blend 4=add 5=mod 6=max)
//   6c desc_base  70 desc_count  74 desc_done(RO)  78 desc_idx(RO)  7c flags(bit0=wrap,bit1=opq)
//   desc_base/desc_count are latched at the doorbell, so software may rewrite them
//   for the next batch (double-buffered rings) while the engine is still draining.
// Performance extension RRP3: flags[3] promises an immutable source until batch
// completion, enabling four 4 KiB texture slots. New start/doorbell invalidates
// all tags. 80 hits / 84 loads / 88 culled pixels / 8c AR / 90 AW are cumulative.
// 94 idle-only control: bit0 exact chunk clipping, bit1 texture cache, bit2
// affine destination prefetch into the second block bank while writing the first.
// 98 capability = 52525033; 9c burst cap = 32/64/128, reset 32. All destination
// bursts and rectangular source bursts still split at 4 KiB boundaries.
//
// flags bit0 "wrap": the staged sw x sh tile repeats across the whole affine
// destination box (sw/sh must be powers of two), so one command draws a whole
// tiled plane instead of one command per visible tile/line.
//
// flags bit1 "opq": write-only keyed source. The staged tile is treated as
// pre-painted: texels equal to cfg_key are skipped (not written), so successive
// wrapped layers composite without reading the destination back. The pixel op is
// forced to KEY and the per-chunk dst read burst is skipped, which is what makes
// a full-screen tiled background write-only instead of read+write.
//
// Descriptor layout (20 words, 80 bytes):
//   [0]op [1]src [2]dst [3]w [4]h [5]ss [6]ds [7]color [8]key [9]alpha
//   [10]m00 [11]m01 [12]m10 [13]m11 [14]u0 [15]v0 [16]sw [17]sh [18]afop [19]flags
module blit_dma_v2(
 input wire clk, reset, ddr_ready,
 input wire [15:0] paddr,
 input wire psel, penable, pwrite,
 input wire [31:0] pwdata,
 output reg [31:0] prdata,
 output wire pready, pslverror, irq,
 // —— 开机"应用中心"：把器件配置控制器暴露给 CPU ——
 // 写 0xb4（bits[31:16]=0xB007）: bit[1:0]=cfg_CBSEL 目标镜像号, bit8=1 拉高
 // cfg_CONFIG 让 FPGA 从 SPI Flash 自我重配置到该镜像。i_cfg_error_n 是配置
 // 控制器的 cfg_ERROR（低有效，1=正常），只做回读诊断。
 output wire [1:0] o_boot_cbsel,
 output wire       o_boot_config,
 input  wire       i_cfg_error_n,
 output wire [31:0] m_awaddr,
 output wire [7:0] m_awlen,
 output wire m_awvalid, input wire m_awready,
 output wire [31:0] m_wdata,
 output wire [3:0] m_wstrb,
 output wire m_wlast, m_wvalid, input wire m_wready,
 output wire [31:0] m_araddr,
 output wire [7:0] m_arlen,
 output wire m_arvalid, input wire m_arready,
 input wire [31:0] m_rdata,
 input wire [1:0] m_rresp,
 input wire m_rlast, m_rvalid, output wire m_rready,
 input wire [1:0] m_bresp, input wire m_bvalid, output wire m_bready
);
localparam IDLE=0, CHECK_MUL=1, CHECK_ADD=2, CHECK=3, ACHK=4, ACHK2=5,
           RUN=6, ASTAGE=7, ARENDER=8, QF_AR=9, QF_RD=10, QLOAD=11,
           FIN_OK=12, FIN_ERR=13, BGWAIT=14, SPWAIT=15, PEND_CHK=16;
localparam R_IDLE=0, R_AR=1, R_RD=2, R_AR2=3, R_RD2=4, R_DONE=5, R_PUBLISH=6;
localparam W_IDLE=0, W_WA=1, W_WD=2, W_WB=3;
localparam AFF_AR=0, AFF_RD=1, AFF_ARD_AR=2, AFF_ARD_RD=3,
           AFF_WA=4, AFF_WD1=5, AFF_WB=6, AFF_SETUP=7;

reg [4:0] state;   // PEND_CHK=16 需要 5 位（原 4 位只能到 15）
reg [2:0] r_state, w_state;
reg [3:0] aff_state;
localparam AFF_ADVANCE=8, AFF_CLIP=9;
reg done, error;
reg [31:0] error_code, cycles, pixels, sequence_id, scratch;
reg [31:0] cfg_op, cfg_src, cfg_dst, cfg_width, cfg_height;
reg [31:0] cfg_ss, cfg_ds, cfg_color, cfg_key;
reg [7:0] cfg_alpha;
reg [31:0] cfg_m00, cfg_m01, cfg_m10, cfg_m11, cfg_u0, cfg_v0;
reg [31:0] cfg_sw, cfg_sh;
reg [2:0] cfg_afop;
reg [31:0] cfg_flags;          // bit0 = affine 源坐标 wrap（平铺）
// 应用中心：选定的启动镜像号 + 重配置触发电平（见 0xb4 写译码）
reg [1:0] boot_cbsel;
reg       boot_config;
// 门铃/批次计数器（只读诊断，抓"引擎丢一批"的现行）
reg [31:0] cnt_db_ok, cnt_db_q, cnt_db_drop, cnt_q_over, cnt_batch, cnt_pend_run;
assign o_boot_cbsel  = boot_cbsel;
assign o_boot_config = boot_config;
reg [31:0] desc_base, desc_count;
// 门铃时锁存的队列基址/条数：CPU 可在引擎执行当前批时把下一批的 desc_base/
// desc_count 写好（双环交替），从而 CPU 与引擎并行、不再空等。
reg [31:0] qf_base, qf_count;
// 1 深提交队列：引擎忙时收下的下一个批（{desc_base,desc_count} 在门铃那一刻锁存）
reg        pend_v;
reg [31:0] pend_base, pend_count;
reg [31:0] desc_done, desc_idx;
reg in_queue;
reg active_rect;   // which engine owns the current command: rect streaming or affine
wire busy = state != IDLE;
wire access = psel && penable;
wire write = access && pwrite && !pslverror;
reg [31:0] source_rows, dest_rows;
reg [63:0] source_end, dest_end;
wire dimensions_ok = cfg_width>0 && cfg_width<=2048 && cfg_height>0 && cfg_height<=2048;
wire affine_op = (cfg_op==7);
wire src_read_op = (cfg_op>=2) && (cfg_op<=6);
wire dst_read_op = (cfg_op>=4) && (cfg_op<=6);
// Opaque/keyed affine source (cfg_flags[1]): the staged tile carries its own
// background (equal to cfg_key), so dst is neither consumed nor read. Forcing
// KEY makes each layer write only its own texels, so additive-looking layers
// composite in any order without blending against dst.
wire aff_opq = cfg_flags[1];
wire aff_dst_read = affine_op && !aff_opq;
// Affine source wrap (cfg_flags[0]): the staged sw x sh tile repeats, so one
// command covers a whole tiled plane (rRootage's background grid, tiled
// patterns, scrolling textures) instead of one command per visible line.
// sw and sh must be powers of two; the wrap is a plain mask on the source
// coordinate's low bits, which is exactly "modulo" for two's-complement
// negatives too (-1 & 7 == 7).
wire aff_wrap = cfg_flags[0];
// sw/sh may be 64, which does not fit in 6 bits (64[5:0]==0): testing the 6-bit
// slice made sw_pow2 false and collapsed every wrapped row onto row 0.
wire [6:0] sw_m = cfg_sw[6:0];
wire [6:0] sh_m = cfg_sh[6:0];
wire sw_pow2 = (sw_m!=0) && ((sw_m & (sw_m-7'd1))==0);
wire sh_pow2 = (sh_m!=0) && ((sh_m & (sh_m-7'd1))==0);
wire dims_aff_ok = cfg_sw>0 && cfg_sw<=64 && cfg_sh>0 && cfg_sh<=64
                && (cfg_sw*cfg_sh)<=4096 && (cfg_afop>=3) && (cfg_afop<=6)
                && (cfg_src>=32'h100000) && (cfg_src[1:0]==0)
                && (cfg_ss[1:0]==0) && (cfg_ss>=cfg_sw*4) && (cfg_ss<=65532)
                && (!aff_wrap || (sw_pow2 && sh_pow2));
// DMA window: 0x00100000..0x00FFFFFF (16 MiB).
wire dest_ok = cfg_dst>=32'h100000 && dest_end<=64'h1000000 && cfg_dst[1:0]==0 && cfg_ds[1:0]==0 && cfg_ds>=cfg_width*4 && cfg_ds<=65532;
wire source_ok = cfg_src>=32'h100000 && source_end<=64'h1000000 && cfg_src[1:0]==0 && cfg_ss[1:0]==0 && cfg_ss>=cfg_width*4 && cfg_ss<=65532;
wire overlap = ({32'b0,cfg_src}<dest_end) && ({32'b0,cfg_dst}<source_end);

// ---- rect block stream (v1) ----
reg [31:0] r_src, r_dst, r_src_row, r_dst_row, r_color;
reg [15:0] r_width, r_remaining, r_rows;
reg [7:0]  r_beats;
reg [6:0]  r_index;
reg        r_buf, r_dst_phase, r_fatal;
reg [31:0] rd_blocks;
reg [7:0]  b_beats [0:1];
reg [31:0] b_dst [0:1];
reg        b_last [0:1], b_valid [0:1], b_busy [0:1];
(* ram_style = "block" *) reg [31:0] fifo  [0:255];
(* ram_style = "block" *) reg [31:0] dfifo [0:255];
(* ram_style = "block" *) reg [31:0] stage [0:4095];
// Eight 4 KiB texture slots; the existing 16 KiB staging RAM is the large slot.
// flags[3] opts into immutable-source caching within one doorbell batch.
// Every new start/doorbell invalidates all tags, so CPU uploads between batches
// need only the existing D-cache flush. Unflagged/mutable sources always reload.
(* ram_style = "block" *) reg [31:0] tex_cache [0:8191];
reg [7:0] tex_valid;
reg [31:0] tex_src[0:7], tex_stride[0:7];
reg [6:0] tex_w[0:7], tex_h[0:7];
reg [2:0] tex_replace, tex_slot;
reg large_valid;
reg [31:0] large_src,large_stride;
reg [6:0] large_w,large_h;
reg tex_small;
reg [2:0] ext_enable; // bit0 BG3; bit1 sparse source pipeline; bit2 extended texture slots
wire tex_fits = (cfg_sw * cfg_sh <= 1024);
reg tex_hit;
reg [2:0] tex_hit_slot;
wire large_hit=large_valid && large_src==cfg_src && large_stride==cfg_ss &&
               large_w==cfg_sw && large_h==cfg_sh;
integer ti;
always @* begin
 tex_hit=0; tex_hit_slot=0;
 for(ti=0;ti<8;ti=ti+1)
  if((ti<4 || ext_enable[2]) && tex_valid[ti] && tex_src[ti]==cfg_src && tex_stride[ti]==cfg_ss &&
     tex_w[ti]==cfg_sw && tex_h[ti]==cfg_sh) begin tex_hit=1; tex_hit_slot=ti[2:0]; end
end
reg [31:0] perf_tex_hit, perf_tex_miss, perf_skip, perf_ar, perf_aw;
reg [31:0] perf_overlap;
reg [7:0] burst_cap; // legal: 32, 64, 128; reset conservatively to 32
reg [2:0] perf_enable; // bit0 clipping, bit1 texture cache, bit2 affine read-ahead

// ---- write engine (rect, v1) ----
reg [7:0]  w_index;
reg [7:0]  w_beats;
reg [31:0] w_dst;
reg        w_buf, w_last;
reg [31:0] wr_blocks;

// ---- affine engine ----
reg [11:0] a_sidx;              // staged pixel index (presented to the operator)
reg [31:0] a_row, a_col_off;    // staging row / column offset
reg [5:0]  a_beats;             // beats in current staging burst
reg [5:0] stage_left;
reg stage_error;
wire [31:0] stage_remaining=cfg_sw-a_col_off;
wire [10:0] stage_page=(13'd4096-{1'b0,r_src[11:0]})>>2;
wire [5:0] stage_cap=stage_remaining<32 ? stage_remaining[5:0] : 6'd32;
wire [5:0] stage_count=stage_page<stage_cap ? stage_page[5:0] : stage_cap;
reg [31:0] a_y, a_col;          // render row / chunk-start column
reg [7:0]  a_cbeats;            // beats in current render chunk
reg [7:0]  a_bin;               // accepted input beat counter
reg [31:0] a_dst, a_rowbase;    // current chunk dest / current row dest base
reg [31:0] a_u, a_v;            // current source coordinates (s16.16)
reg [31:0] a_urole, a_vrole;    // row-start coordinates
reg        a_last_chunk_w, a_last_row_w;
// Prefetch the next destination block while the current block writes. Two
// banks of dfifo are owned independently until RLAST / B retirement.
reg a_dbuf, a_have_dst;
reg [1:0] pf_state;
reg pf_buf, pf_valid, pf_error;
reg [7:0] pf_index, pf_beats;
reg [31:0] pf_addr;
wire [31:0] pf_next_addr = a_last_chunk_w ? a_rowbase+cfg_ds : a_dst+a_cbeats*4;
wire [31:0] pf_rem = a_last_chunk_w ? cfg_width : cfg_width-a_col-a_cbeats;
wire [12:0] pf_cap = pf_rem<burst_cap ? pf_rem[12:0] : {5'b0,burst_cap};
wire [12:0] pf_page = (13'd4096-{1'b0,pf_next_addr[11:0]})>>2;
wire [7:0] pf_next_beats = pf_cap<pf_page ? pf_cap[7:0] : pf_page[7:0];

reg [12:0] chunk;
always @* begin
 chunk = r_remaining<burst_cap ? r_remaining : {5'b0,burst_cap};
 if(chunk > ((13'd4096-{1'b0,r_dst[11:0]})>>2)) chunk=(13'd4096-{1'b0,r_dst[11:0]})>>2;
 if(src_read_op && chunk > ((13'd4096-{1'b0,r_src[11:0]})>>2)) chunk=(13'd4096-{1'b0,r_src[11:0]})>>2;
end
wire [7:0] chunk8 = chunk[7:0];

// affine chunk geometry for the chunk whose destination starts at a_next_dst
wire [31:0] a_next_dst = a_rowbase + a_col*4;
wire [31:0] a_rem = cfg_width - a_col;
wire [12:0] a_cw = (a_rem<burst_cap) ? a_rem[12:0] : {5'b0,burst_cap};
wire [31:0] a_bmax = (13'd4096-{1'b0,a_next_dst[11:0]})>>2;
wire [12:0] a_chunk = (a_cw>a_bmax[12:0]) ? a_bmax[12:0] : a_cw;
// Reject a whole chunk only when BOTH endpoints lie beyond the same source
// edge. Signed wide arithmetic prevents false rejection across s16.16 wrap.
// This is exact clipping, not an approximation of the line/alpha operation.
wire signed [38:0] clip_u0 = {{7{a_urole[31]}},a_urole};
wire signed [38:0] clip_v0 = {{7{a_vrole[31]}},a_vrole};
wire signed [38:0] clip_du = {{7{cfg_m00[31]}},cfg_m00};
wire signed [38:0] clip_dv = {{7{cfg_m10[31]}},cfg_m10};
wire signed [8:0] clip_steps = $signed({1'b0,a_cbeats}) - 9'sd1;
wire signed [38:0] clip_u1 = clip_u0 + clip_du * clip_steps;
wire signed [38:0] clip_v1 = clip_v0 + clip_dv * clip_steps;
wire clip_no_wrap = clip_u1>=-39'sd2147483648 && clip_u1<=39'sd2147483647 &&
                    clip_v1>=-39'sd2147483648 && clip_v1<=39'sd2147483647;
wire clip_out = (clip_u0<0 && clip_u1<0) || (clip_v0<0 && clip_v1<0) ||
 (clip_u0>=$signed({16'b0,sw_m,16'b0}) && clip_u1>=$signed({16'b0,sw_m,16'b0})) ||
 (clip_v0>=$signed({16'b0,sh_m,16'b0}) && clip_v1>=$signed({16'b0,sh_m,16'b0}));
wire clip_empty = perf_enable[0] && !aff_wrap && (!aff_opq || cfg_key==0) && clip_no_wrap && clip_out;
// remainder of the staging row after the burst currently being set up
wire [31:0] a_stage_rem = cfg_sw - a_col_off - a_beats;

// affine source stepping
wire signed [15:0] aff_sx = a_u[31:16];
wire signed [15:0] aff_sy = a_v[31:16];
wire aff_in_ok = (aff_sx>=0) && (aff_sx<$signed({9'b0,sw_m}))
              && (aff_sy>=0) && (aff_sy<$signed({9'b0,sh_m}));
wire [31:0] a_u_n = a_u + cfg_m00;
wire [31:0] a_v_n = a_v + cfg_m10;
wire signed [15:0] aff_nx = a_u_n[31:16];
wire signed [15:0] aff_ny = a_v_n[31:16];
wire aff_n_ok = aff_wrap || ((aff_nx>=0) && (aff_nx<$signed({9'b0,sw_m}))
                          && (aff_ny>=0) && (aff_ny<$signed({9'b0,sh_m})));
wire [5:0] aff_mx = sw_m[5:0]-6'd1;   // sw=64 -> 0-1 = 63 (correct mask)
wire [5:0] aff_my = sh_m[5:0]-6'd1;
wire [11:0] aff_n_idx = aff_wrap
   ? ({5'b0,(aff_ny[5:0]&aff_my)}*{5'b0,sw_m} + {6'b0,(aff_nx[5:0]&aff_mx)})
   : (aff_ny[5:0]*sw_m + {6'b0,aff_nx[5:0]});
// setup-cycle index from the row-start coordinates
wire signed [15:0] aff_sx0 = a_urole[31:16];
wire signed [15:0] aff_sy0 = a_vrole[31:16];
wire aff_sx0_ok = (aff_sx0>=0) && (aff_sx0<$signed({9'b0,sw_m}))
               && (aff_sy0>=0) && (aff_sy0<$signed({9'b0,sh_m}));
wire [11:0] aff_s0_idx = aff_wrap
   ? ({5'b0,(aff_sy0[5:0]&aff_my)}*{5'b0,sw_m} + {6'b0,(aff_sx0[5:0]&aff_mx)})
   : (aff_sy0[5:0]*sw_m + {6'b0,aff_sx0[5:0]});

assign pready=1'b1;
// While busy only the scratch register used to be writable. desc_base/desc_count are
// now latched at the doorbell, so software may safely rewrite them during execution
// (double-buffered rings): allow those two as well. The doorbell itself (0x08) stays
// gated by !busy, so batches still execute one at a time.
assign pslverror=access && ((paddr[1:0]!=0) ||
             (pwrite && busy && paddr!=16'h3c && paddr!=16'h6c && paddr!=16'h70));
assign irq=done;

// AXI read channel: shared by rect engine, affine engine, queue fetch.
wire bg_own=state==BGWAIT;
wire sp_own=state==SPWAIT;
wire sp_start=state==ARENDER && aff_state==AFF_SETUP && ext_enable[1];
wire sp_done,sp_arvalid,sp_rready,sp_awvalid,sp_wvalid,sp_wlast,sp_bready;
wire [31:0] sp_error,sp_skip,sp_overlap,sp_araddr,sp_awaddr,sp_wdata;
wire [7:0] sp_arlen,sp_awlen;
wire [3:0] sp_wstrb;
wire [11:0] sp_tex_addr;
wire a_in_fire;
wire [11:0] texture_addr=sp_own ? sp_tex_addr :
 ((aff_state==AFF_WD1 && a_in_fire && aff_n_ok) ? aff_n_idx : a_sidx);
reg [31:0] small_texture_q,large_texture_q;
always @(posedge clk) begin
 small_texture_q<=tex_cache[{tex_slot,texture_addr[9:0]}];
 large_texture_q<=stage[texture_addr];
end
wire [31:0] texture_data=tex_small ? small_texture_q : large_texture_q;
affine_sparse u_sparse(.clk(clk),.reset(reset),.start(sp_start),
 .dst(cfg_dst),.width(cfg_width),.height(cfg_height),.stride(cfg_ds),
 .m00(cfg_m00),.m01(cfg_m01),.m10(cfg_m10),.m11(cfg_m11),.u0(cfg_u0),.v0(cfg_v0),
 .sw(sw_m),.sh(sh_m),.wrap(aff_wrap),.opq(aff_opq),.op(cfg_afop),
 .color_key(cfg_key),.alpha(cfg_alpha),.cap(burst_cap),
 .tex_addr(sp_tex_addr),.tex_data(texture_data),.done(sp_done),.error(sp_error),
 .skipped(sp_skip),.overlap_cycles(sp_overlap),
 .araddr(sp_araddr),.arlen(sp_arlen),.arvalid(sp_arvalid),.arready(m_arready),
 .rdata(m_rdata),.rresp(m_rresp),.rlast(m_rlast),.rvalid(m_rvalid),.rready(sp_rready),
 .awaddr(sp_awaddr),.awlen(sp_awlen),.awvalid(sp_awvalid),.awready(m_awready),
 .wdata(sp_wdata),.wstrb(sp_wstrb),.wlast(sp_wlast),.wvalid(sp_wvalid),.wready(m_wready),
 .bresp(m_bresp),.bvalid(m_bvalid),.bready(sp_bready));
wire bg_valid_params=cfg_src>=32'h100000 && cfg_src[1:0]==0 && cfg_src<=32'hffffa0 &&
                    cfg_key<=cfg_width && cfg_sw<=cfg_width-cfg_key &&
                    (({32'b0,cfg_src}+96<={32'b0,cfg_dst}) || ({32'b0,cfg_src}>=dest_end));
wire bg_start=state==CHECK && cfg_op==8 && ext_enable[0] && ddr_ready && dimensions_ok && dest_ok && bg_valid_params;
wire bg_done,bg_busy,bg_arvalid,bg_rready,bg_awvalid,bg_wvalid,bg_wlast,bg_bready;
wire [31:0] bg_error,bg_araddr,bg_awaddr,bg_wdata;
wire [7:0] bg_arlen,bg_awlen;
bg3_engine u_bg3(.clk(clk),.reset(reset),.start(bg_start),
 .param_addr(cfg_src),.dst(cfg_dst),.width(cfg_width),.height(cfg_height),.stride(cfg_ds),
 .clear_color(cfg_color),.field_x(cfg_key),.field_w(cfg_sw),.cap(burst_cap),
 .u_half(cfg_m00),.v_half(cfg_m11),   // op8 借 word10/13 传“半像素”线宽阈值（仿射路径不用这两字）
 .field_only(cfg_ss[0]),              // op8 借 word5 bit0：只写场地（外侧是静态底色）
 .bleed(cfg_ss[15:8]),                // word5 bit[15:8]：边带宽度（给 HUD/精灵溢出留的）
 .busy(bg_busy),.done(bg_done),.error_code(bg_error),
 .araddr(bg_araddr),.arlen(bg_arlen),.arvalid(bg_arvalid),.arready(m_arready && bg_own),
 .rdata(m_rdata),.rresp(m_rresp),.rlast(m_rlast),.rvalid(m_rvalid && bg_own),.rready(bg_rready),
 .awaddr(bg_awaddr),.awlen(bg_awlen),.awvalid(bg_awvalid),.awready(m_awready && bg_own),
 .wdata(bg_wdata),.wlast(bg_wlast),.wvalid(bg_wvalid),.wready(m_wready && bg_own),
 .bresp(m_bresp),.bvalid(m_bvalid && bg_own),.bready(bg_bready));
reg [4:0] qleft;
reg [4:0] dbeat;
reg qerror;
wire [31:0] qaddr=qf_base+desc_idx*80+{25'b0,dbeat,2'b0};
wire [10:0] qpage=(13'd4096-{1'b0,qaddr[11:0]})>>2;
wire [4:0] qbeats=qpage<(20-dbeat) ? qpage[4:0] : 20-dbeat;
assign m_araddr = sp_own ? sp_araddr : bg_own ? bg_araddr :
 (r_state==R_AR)         ? r_src :
 (r_state==R_AR2)        ? r_dst :
 (aff_state==AFF_AR)     ? r_src :
 (aff_state==AFF_ARD_AR) ? a_dst :
 (pf_state==1)          ? pf_addr :
 (state==QF_AR)          ? qaddr : 32'h0;
assign m_arlen = sp_own ? sp_arlen : bg_own ? bg_arlen :
 (r_state==R_AR)  ? r_beats-8'd1 :
 (r_state==R_AR2) ? r_beats-8'd1 :
 (aff_state==AFF_AR)     ? {2'b0,stage_count}-8'd1 :
 (aff_state==AFF_ARD_AR) ? a_cbeats-8'd1 :
 (pf_state==1)          ? pf_beats-8'd1 :
 (state==QF_AR)      ? {3'b0,qbeats}-8'd1 : 8'd0;
assign m_arvalid = sp_own ? sp_arvalid : bg_own ? bg_arvalid : (r_state==R_AR) || (r_state==R_AR2)
                || (aff_state==AFF_AR) || (aff_state==AFF_ARD_AR) || (state==QF_AR) || (pf_state==1);
assign m_rready = sp_own ? sp_rready : bg_own ? bg_rready : (r_state==R_RD) || (r_state==R_RD2)
               || (aff_state==AFF_RD) || (aff_state==AFF_ARD_RD) || (state==QF_RD) || (pf_state==2);

// ---- Pixel operator ----
// op_sel numbering: 0=solid 1=copy 2=key 3=blend 4=add 5=mod (rect op N -> N-1).
// flags bit1 forces KEY for the affine path (painted tile, dst untouched).
wire [2:0] op_sel = affine_op ? (aff_opq ? 3'd2 : cfg_afop)
                              : (cfg_op<=6 ? cfg_op[2:0]-3'd1 : 3'd0);
wire [7:0] src_idx = {w_buf, w_index[6:0]};
wire [31:0] op_src = fifo[src_idx];
wire [7:0] dst_rd_idx = affine_op ? {a_dbuf,a_bin[6:0]} : src_idx;
wire op_in_valid, op_in_ready;
wire [7:0] dst_a_next = a_bin+8'd1;
wire [7:0] dst_w_next = w_index+8'd1;
wire [7:0] dst_load_idx = (op_in_valid && op_in_ready) ?
    (affine_op ? {a_dbuf,dst_a_next[6:0]} : {w_buf,dst_w_next[6:0]}) : dst_rd_idx;
reg [31:0] dst_word;
// Synchronous BRAM read. Request the next pixel on the same edge that the
// operator accepts the current pixel; hold/re-read the current address under
// backpressure. WA supplies the initial read latency before any input is valid.
always @(posedge clk) dst_word<=dfifo[dst_load_idx];
wire [31:0] op_dst = dst_read_op ? dst_word : r_color;
wire [31:0] aff_stage_word = texture_data;
// 平铺时源永远有效（wrap 的坐标一定落在贴图内），所以没有"越界丢像素"
wire [31:0] aff_src_pixel = (aff_wrap || aff_in_ok) ? aff_stage_word : 32'h0;
wire [31:0] aff_dst_pixel = dst_word;
// The shared AXI read port has exactly one owner. Explicitly mux its write
// address before the RAM so synthesis sees one write port and one read port,
// rather than constructing a large multiport register file.
wire dst_wr_en = m_rvalid && (r_state==R_RD2 || aff_state==AFF_ARD_RD || pf_state==2);
wire [7:0] dst_wr_idx = pf_state==2 ? {pf_buf,pf_index[6:0]} :
                       (r_state==R_RD2 ? {r_buf,r_index} : {a_dbuf,a_bin[6:0]});
always @(posedge clk) if(dst_wr_en) dfifo[dst_wr_idx]<=m_rdata;
assign op_in_valid = ((w_state==W_WD) && (w_index < w_beats))
                || ((aff_state==AFF_WD1) && (a_bin < a_cbeats));
wire op_in_last = ((w_state==W_WD) && (w_index==w_beats-1))
               || ((aff_state==AFF_WD1) && (a_bin==a_cbeats-1));
wire op_out_valid, op_out_write, op_out_last;
wire [31:0] op_out_pixel;
assign a_in_fire = op_in_valid && op_in_ready;
pixel_operator_v2 u_pixel_operator(
 .clk(clk), .reset(reset),
 .in_valid(op_in_valid), .in_ready(op_in_ready), .in_last(op_in_last), .op(op_sel),
 .src_pixel(affine_op ? aff_src_pixel : op_src),
 .dst_pixel(affine_op ? aff_dst_pixel : op_dst),
 .solid_pixel(r_color),
 .color_key(cfg_key), .global_alpha(cfg_alpha),
 .out_valid(op_out_valid), .out_ready(m_wready), .out_last(op_out_last),
 .out_pixel(op_out_pixel), .out_write(op_out_write)
);
assign m_wvalid = sp_own ? sp_wvalid : bg_own ? bg_wvalid : op_out_valid;
assign m_wdata  = sp_own ? sp_wdata : bg_own ? bg_wdata : op_out_pixel;
assign m_wstrb  = sp_own ? sp_wstrb : bg_own ? 4'hf : (op_out_write ? 4'hf : 4'b0000);
assign m_wlast  = sp_own ? sp_wlast : bg_own ? bg_wlast : op_out_valid && op_out_last;
// The write channel is owned by whichever engine holds the command; a stale
// aff_state after an affine command must not hijack the next rect burst.
wire aff_own = !active_rect && (aff_state==AFF_WA || aff_state==AFF_WD1 || aff_state==AFF_WB);
// AW is a one-cycle handshake: keep AWVALID only in AFF_WA. Leaving it asserted
// through AFF_WD1 (while the W beats stream) makes a real DDR port with a write
// address FIFO accept a phantom second burst, after which the first burst never
// gets its data and the port wedges - taking the CPU's DDR traffic with it.
wire aff_aw  = !active_rect && (aff_state==AFF_WA);
assign m_awaddr = sp_own ? sp_awaddr : bg_own ? bg_awaddr : (aff_aw ? a_dst : w_dst);
assign m_awlen  = sp_own ? sp_awlen : bg_own ? bg_awlen : (aff_aw ? a_cbeats-8'd1 : w_beats-8'd1);
assign m_awvalid = sp_own ? sp_awvalid : bg_own ? bg_awvalid : (w_state==W_WA && active_rect) || aff_aw;
assign m_bready = sp_own ? sp_bready : bg_own ? bg_bready : (w_state==W_WB && active_rect) || (aff_state==AFF_WB && !active_rect);

always @* begin
 case(paddr)
  16'h00: prdata=32'h424c5432; // BLT2
  16'h04: prdata={26'b0,pend_v,ddr_ready,error,done,busy};   // bit4 = 已有排队批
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
  16'h44: prdata={24'b0,cfg_alpha};
  16'h48: prdata=cfg_m00;
  16'h4c: prdata=cfg_m01;
  16'h50: prdata=cfg_m10;
  16'h54: prdata=cfg_m11;
  16'h58: prdata=cfg_u0;
  16'h5c: prdata=cfg_v0;
  16'h60: prdata=cfg_sw;
  16'h64: prdata=cfg_sh;
  16'h68: prdata={29'b0,cfg_afop};
  16'h7c: prdata=cfg_flags;
  16'h6c: prdata=desc_base;
  16'h70: prdata=desc_count;
  16'h74: prdata=desc_done;
  16'h78: prdata=desc_idx;
  16'h80: prdata=perf_tex_hit;
  16'h84: prdata=perf_tex_miss;
  16'h88: prdata=perf_skip;
  16'h8c: prdata=perf_ar;
  16'h90: prdata=perf_aw;
  16'h94: prdata={29'b0,perf_enable};
  16'h9c: prdata={24'b0,burst_cap};
  16'h98: prdata=32'h52525033; // RRP3: configurable bursts + affine read-ahead
  16'ha0: prdata=32'h52525034; // RRP4 extension header; retain RRP3 legacy controls
  16'ha4: prdata=32'h1f; // bit3 = doorbell queue; bit4 = boot center (CBSEL/CONFIG)
  16'ha8: prdata={29'b0,ext_enable};
  16'hac: prdata=32'h26091504; // hardware build revision (+boot center CBSEL/CONFIG)
  16'hb0: prdata=perf_overlap; // sampling cycles overlapping DDR read/mix/write
  16'hb4: prdata={22'b0,i_cfg_error_n,boot_config,6'b0,boot_cbsel}; // 应用中心：镜像号/触发/配置正常
  16'hb8: prdata=cnt_db_ok;
  16'hbc: prdata=cnt_db_q;
  16'hc0: prdata=cnt_db_drop;
  16'hc4: prdata=cnt_q_over;
  16'hc8: prdata=cnt_batch;
  16'hcc: prdata=cnt_pend_run;
  default: prdata=0;
 endcase
end

reg [31:0] dregs [0:19];

integer bi;
always @(posedge clk) begin
 if(reset) begin
  state<=IDLE; r_state<=R_IDLE; w_state<=W_IDLE; aff_state<=AFF_SETUP;
  done<=0; error<=0; error_code<=0; cycles<=0; pixels<=0; sequence_id<=0; scratch<=0;
  cfg_op<=0; cfg_src<=0; cfg_dst<=0; cfg_width<=0; cfg_height<=0; cfg_ss<=0; cfg_ds<=0;
  cfg_color<=0; cfg_key<=0; cfg_alpha<=8'hff;
  cfg_m00<=0; cfg_m01<=0; cfg_m10<=0; cfg_m11<=0; cfg_u0<=0; cfg_v0<=0;
  cfg_sw<=0; cfg_sh<=0; cfg_afop<=3'd4; cfg_flags<=0;
  desc_base<=0; desc_count<=0; desc_done<=0; desc_idx<=0; qf_base<=0; qf_count<=0; in_queue<=0; active_rect<=0;
  pend_v<=1'b0; pend_base<=0; pend_count<=0;
  r_src<=0; r_dst<=0; r_src_row<=0; r_dst_row<=0; r_color<=0; r_width<=0; r_remaining<=0; r_rows<=0;
  r_beats<=0; r_index<=0; r_buf<=0; r_dst_phase<=0; r_fatal<=0; rd_blocks<=0;
  w_index<=0; w_beats<=0; w_dst<=0; w_buf<=0; w_last<=0; wr_blocks<=0;
  source_rows<=0; dest_rows<=0; source_end<=0; dest_end<=0;
  a_sidx<=0; a_row<=0; a_col_off<=0; a_beats<=0; a_y<=0; a_col<=0; a_cbeats<=0;
  a_bin<=0; a_dst<=0; a_rowbase<=0; a_u<=0; a_v<=0; a_urole<=0; a_vrole<=0;
  a_last_chunk_w<=0; a_last_row_w<=0;
  dbeat<=0;qleft<=0;qerror<=0;
  tex_valid<=0; tex_replace<=0; tex_slot<=0; tex_small<=0;
  large_valid<=0;large_src<=0;large_stride<=0;large_w<=0;large_h<=0;
  stage_left<=0;stage_error<=0;
  perf_tex_hit<=0; perf_tex_miss<=0; perf_skip<=0; perf_ar<=0; perf_aw<=0;
  perf_overlap<=0;
  perf_enable<=7; burst_cap<=32;
  boot_cbsel<=0; boot_config<=0;
  cnt_db_ok<=0; cnt_db_q<=0; cnt_db_drop<=0; cnt_q_over<=0; cnt_batch<=0; cnt_pend_run<=0;
  ext_enable<=0;
  pf_state<=0; pf_valid<=0; pf_error<=0; pf_index<=0; pf_beats<=0; pf_addr<=0;
  pf_buf<=0; a_dbuf<=0; a_have_dst<=0;
  for(bi=0;bi<2;bi=bi+1) begin b_beats[bi]<=0; b_dst[bi]<=0; b_last[bi]<=0; b_valid[bi]<=0; b_busy[bi]<=0; end
 end else begin
  if(busy) cycles<=cycles+1;
  if(m_arvalid && m_arready) perf_ar<=perf_ar+1;
  if(m_awvalid && m_awready) perf_aw<=perf_aw+1;
  if(write) begin
   case(paddr)
    16'h0c: cfg_op<=pwdata;
    16'h10: cfg_src<=pwdata;
    16'h14: cfg_dst<=pwdata;
    16'h18: cfg_width<=pwdata;
    16'h1c: cfg_height<=pwdata;
    16'h20: cfg_ss<=pwdata;
    16'h24: cfg_ds<=pwdata;
    16'h28: cfg_color<=pwdata;
    16'h40: cfg_key<=pwdata;
    16'h44: cfg_alpha<=pwdata[7:0];
    16'h48: cfg_m00<=pwdata;
    16'h4c: cfg_m01<=pwdata;
    16'h50: cfg_m10<=pwdata;
    16'h54: cfg_m11<=pwdata;
    16'h58: cfg_u0<=pwdata;
    16'h5c: cfg_v0<=pwdata;
    16'h60: cfg_sw<=pwdata;
    16'h64: cfg_sh<=pwdata;
    16'h68: cfg_afop<=pwdata[2:0];
    16'h7c: cfg_flags<=pwdata;
    16'h6c: desc_base<=pwdata;
    16'h70: desc_count<=pwdata;
    16'h3c: scratch<=pwdata;
    16'h9c: if(pwdata==32 || pwdata==64 || pwdata==128) burst_cap<=pwdata[7:0];
    16'h94: begin perf_enable<=pwdata[2:0]; tex_valid<=0;large_valid<=0; end
    16'ha8: begin ext_enable<=pwdata[2:0];tex_valid<=0;large_valid<=0;tex_replace<=0;end
    // 应用中心：选镜像 + 触发重配置。magic 保护：不是 0xB007 的高 16 位就整条忽略。
    16'hb4: if(pwdata[31:16]==16'hB007) begin boot_cbsel<=pwdata[1:0]; boot_config<=pwdata[8]; end
    16'h08: begin
     if(pwdata[0] && !busy) begin tex_valid<=0;large_valid<=0; tex_replace<=0; end
     // 门上门的纹理缓存失效移到“每批开始”时做（见 PEND_CHK 与门铃立即启动处）
     if(pwdata[1]) begin done<=0; error<=0; error_code<=0; end
     if(pwdata[0] && !busy) begin
      done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
      sequence_id<=sequence_id+1;
      in_queue<=0;
      state<=CHECK_MUL;
     end
     if(pwdata[2] && ddr_ready && desc_count>0) begin
      if(!busy) begin
       cnt_db_ok<=cnt_db_ok+1;
       tex_valid<=0; large_valid<=0; tex_replace<=0;   // 新批开始：清纹理缓存标签
       done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
       sequence_id<=sequence_id+1;
       qf_base<=desc_base; qf_count<=desc_count;   // 锁存本批参数
       desc_idx<=0; in_queue<=1;
       dbeat<=0;qerror<=0;
       state<=QF_AR;
      end else begin
       // 引擎忙：排队，当前批结束后自动启动（CPU 不必自旋等 idle）
       cnt_db_q<=cnt_db_q+1;
       if(pend_v) cnt_q_over<=cnt_q_over+1;   // 已在排队：这一批会被覆盖丢掉
       pend_v<=1'b1; pend_base<=desc_base; pend_count<=desc_count;
      end
     end else if(pwdata[2]) cnt_db_drop<=cnt_db_drop+1;   // 门铃但 desc_count==0
    end
   endcase
  end
  case(state)
   CHECK_MUL: begin
    source_rows<=(cfg_height[15:0]-16'd1)*cfg_ss[15:0];
    dest_rows<=(cfg_height[15:0]-16'd1)*cfg_ds[15:0];
    state<=CHECK_ADD;
   end
   CHECK_ADD: begin
    source_end<={32'b0,cfg_src}+{32'b0,source_rows}+{32'b0,cfg_width}*4;
    dest_end<={32'b0,cfg_dst}+{32'b0,dest_rows}+{32'b0,cfg_width}*4;
    state<=CHECK;
   end
   CHECK: begin
    if(!ddr_ready || !dimensions_ok || !dest_ok || (cfg_op<1 || cfg_op>8)) begin
     error_code<=1; state<=FIN_ERR;
    end else if(cfg_op==8) begin
     if(!ext_enable[0] || !bg_valid_params) begin error_code<=1;state<=FIN_ERR;end
     else begin active_rect<=0;r_state<=R_IDLE;w_state<=W_IDLE;aff_state<=AFF_SETUP;state<=BGWAIT;end
    end else if(affine_op) begin
     if(!dims_aff_ok) begin error_code<=1; state<=FIN_ERR; end
     else begin source_rows<=(cfg_sh[15:0]-16'd1)*cfg_ss[15:0]; state<=ACHK; end
    end else begin
     if((cfg_op>=2) && (!source_ok || overlap)) begin error_code<=1; state<=FIN_ERR; end
     else begin
      r_color<=cfg_color;
      r_width<=cfg_width[15:0]; r_remaining<=cfg_width[15:0]; r_rows<=cfg_height[15:0];
      r_beats<=chunk8; r_index<=0; r_buf<=0; r_dst_phase<=0; r_fatal<=0; rd_blocks<=0;
      r_src_row<=cfg_src; r_dst_row<=cfg_dst;
      r_src<=cfg_src; r_dst<=cfg_dst;
      r_state<=R_IDLE;
      w_index<=0; w_beats<=0; w_dst<=0; w_buf<=0; w_last<=0; wr_blocks<=0;
      w_state<=W_IDLE;
      for(bi=0;bi<2;bi=bi+1) begin b_valid[bi]<=0; b_busy[bi]<=0; end
      active_rect<=1;
      state<=RUN;
     end
    end
   end
   ACHK: begin
    a_dbuf<=0; a_have_dst<=0; pf_valid<=0; pf_error<=0;
    active_rect<=0;
    source_end<={32'b0,cfg_src}+{32'b0,source_rows}+{32'b0,cfg_sw}*4;
    r_src<=cfg_src; r_color<=cfg_color;
    a_sidx<=0; a_row<=0; a_col_off<=0; a_y<=0; a_col<=0;
    a_rowbase<=cfg_dst; a_urole<=cfg_u0; a_vrole<=cfg_v0;
    a_beats<=(cfg_sw<32 ? cfg_sw[5:0] : 6'd32);
    state<=ACHK2;
   end
   ACHK2: begin
    if(source_end>64'h1000000) begin error_code<=1; state<=FIN_ERR; end
    else if(perf_enable[1] && cfg_flags[3] && tex_fits && tex_hit) begin
     tex_small<=1; tex_slot<=tex_hit_slot;
     perf_tex_hit<=perf_tex_hit+1;
     state<=ARENDER; aff_state<=AFF_SETUP;
    end else if(perf_enable[1] && cfg_flags[3] && ext_enable[2] && !tex_fits && large_hit) begin
     tex_small<=0;perf_tex_hit<=perf_tex_hit+1;
     state<=ARENDER;aff_state<=AFF_SETUP;
    end else begin
     tex_small<=perf_enable[1] && cfg_flags[3] && tex_fits; tex_slot<=tex_replace;
     if(perf_enable[1] && cfg_flags[3] && tex_fits) begin
      tex_valid[tex_replace]<=0;
      tex_src[tex_replace]<=cfg_src; tex_stride[tex_replace]<=cfg_ss;
      tex_w[tex_replace]<=sw_m; tex_h[tex_replace]<=sh_m;
      tex_replace<=ext_enable[2] ? tex_replace+3'd1 : {1'b0,tex_replace[1:0]+2'd1};
     end else begin
      // ALL staging writes invalidate the shared large slot, including mutable
      // small textures that do not opt into the small cache.
      large_valid<=0;large_src<=cfg_src;large_stride<=cfg_ss;
      large_w<=sw_m;large_h<=sh_m;
     end
     perf_tex_miss<=perf_tex_miss+1;
     state<=ASTAGE; aff_state<=AFF_AR;
    end
   end
   RUN: begin
    if(r_fatal) begin
     error_code<=2; state<=FIN_ERR;
    end else case(r_state)
     R_IDLE: if(!b_valid[r_buf] && !b_busy[r_buf]) begin
      r_beats<=chunk8;
      if(src_read_op) r_state<=R_AR;
      else begin
       b_beats[r_buf]<=chunk8; b_dst[r_buf]<=r_dst;
       b_last[r_buf]<=((r_remaining==chunk8) && (r_rows==16'd1));
       b_valid[r_buf]<=1'b1; rd_blocks<=rd_blocks+1;
       if((r_remaining==chunk8) && (r_rows==16'd1)) r_state<=R_DONE;
       else begin
        if(r_remaining==chunk8) begin
         r_rows<=r_rows-1; r_remaining<=r_width;
         r_src_row<=r_src_row+cfg_ss; r_dst_row<=r_dst_row+cfg_ds;
         r_src<=r_src_row+cfg_ss; r_dst<=r_dst_row+cfg_ds;
        end else begin
         r_remaining<=r_remaining-chunk8; r_src<=r_src+chunk8*4; r_dst<=r_dst+chunk8*4;
        end
        r_buf<=~r_buf; r_state<=R_IDLE;
       end
      end
     end
     R_AR: if(m_arready) begin r_index<=0; r_state<=R_RD; end
     R_RD: if(m_rvalid) begin
      fifo[{r_buf,r_index}]<=m_rdata;
      if(m_rresp!=0 || (m_rlast != (r_index==r_beats-1))) r_fatal<=1;
      if(m_rlast) begin
       if(dst_read_op && !r_dst_phase) begin r_dst_phase<=1; r_index<=0; r_state<=R_AR2; end
       else begin r_dst_phase<=0; r_state<=R_PUBLISH; end
      end else if(r_index<127) r_index<=r_index+1;
     end
     R_AR2: if(m_arready) begin r_index<=0; r_state<=R_RD2; end
     R_RD2: if(m_rvalid) begin
      if(m_rresp!=0 || (m_rlast != (r_index==r_beats-1))) r_fatal<=1;
      if(m_rlast) begin r_dst_phase<=0; r_state<=R_PUBLISH; end
      else if(r_index<127) r_index<=r_index+1;
     end
     R_PUBLISH: begin
      b_beats[r_buf]<=r_beats; b_dst[r_buf]<=r_dst;
      b_last[r_buf]<=((r_remaining==r_beats) && (r_rows==16'd1));
      b_valid[r_buf]<=1'b1; rd_blocks<=rd_blocks+1;
      if((r_remaining==r_beats) && (r_rows==16'd1)) r_state<=R_DONE;
      else begin
       if(r_remaining==r_beats) begin
        r_rows<=r_rows-1; r_remaining<=r_width;
        r_src_row<=r_src_row+cfg_ss; r_dst_row<=r_dst_row+cfg_ds;
        r_src<=r_src_row+cfg_ss; r_dst<=r_dst_row+cfg_ds;
       end else begin
        r_remaining<=r_remaining-r_beats; r_src<=r_src+r_beats*4; r_dst<=r_dst+r_beats*4;
       end
       r_buf<=~r_buf; r_state<=R_IDLE;
      end
     end
     R_DONE: ;
     default: r_state<=R_IDLE;
    endcase
   end
   ASTAGE: begin
    case(aff_state)
     AFF_AR: if(m_arready) begin
      a_beats<=stage_count;stage_left<=stage_count;stage_error<=0;aff_state<=AFF_RD;
     end
     AFF_RD: if(m_rvalid) begin
      if(tex_small) tex_cache[{tex_slot,a_sidx[9:0]}]<=m_rdata;
      else stage[a_sidx]<=m_rdata;
      a_sidx<=a_sidx+1;
      stage_left<=stage_left-1;
      if(m_rresp!=0 || m_rlast!=(stage_left==1)) stage_error<=1;
      if(m_rlast) begin
       if(stage_error || m_rresp!=0 || stage_left!=1) begin error_code<=2;state<=FIN_ERR;end
       else begin
       if(a_col_off+a_beats>=cfg_sw) begin
        a_col_off<=0;
        if(a_row+1>=cfg_sh) begin
         if(tex_small) tex_valid[tex_slot]<=1;
         else if(perf_enable[1] && cfg_flags[3] && ext_enable[2] && !tex_fits) large_valid<=1;
         state<=ARENDER; aff_state<=AFF_SETUP;
        end else begin
         a_row<=a_row+1;
         r_src<=cfg_src+(a_row+1)*cfg_ss;
         a_beats<=(cfg_sw<32 ? cfg_sw[5:0] : 6'd32);
         aff_state<=AFF_AR;
        end
       end else begin
        a_col_off<=a_col_off+a_beats;
        r_src<=r_src+a_beats*4;
        a_beats<=(a_stage_rem<32) ? a_stage_rem[5:0] : 6'd32;
        aff_state<=AFF_AR;
       end
       end
      end
     end
     default: aff_state<=AFF_AR;
    endcase
   end
   ARENDER: if(sp_start) state<=SPWAIT;
   else begin
    case(aff_state)
     AFF_SETUP: begin
      `ifdef AFFDBG
      $display("SETUP t=%0t y=%0d col=%0d rb=%h nextdst=%h chunk=%0d lc=%0d lr=%0d u0=%h v0=%h cbe=%0d",
        $time, a_y, a_col, a_rowbase, a_next_dst, a_chunk,
        (a_col+a_chunk>=cfg_width), (a_y==cfg_height-1), a_urole, a_vrole, a_chunk[5:0]);
      `endif
      a_dst<=a_next_dst;
      a_cbeats<=a_chunk[7:0];
      a_last_chunk_w<=(a_col+a_chunk>=cfg_width);
      a_last_row_w<=(a_y==cfg_height-1);
      a_u<=a_urole; a_v<=a_vrole; a_bin<=0;
      a_have_dst<=pf_valid; pf_valid<=0;
      a_sidx<=(aff_wrap || aff_sx0_ok) ? aff_s0_idx : 12'h0;
      // Register chunk geometry before the DSP endpoint calculation. This
      // separates width/boundary arbitration from the clipping critical path.
      aff_state<= (perf_enable[0] && !aff_wrap) ? AFF_CLIP :
                  ((aff_dst_read && !pf_valid) ? AFF_ARD_AR : AFF_WA);
     end
     AFF_CLIP: begin
      if(clip_empty) begin
       a_u<=clip_u1[31:0] + cfg_m00;
       a_v<=clip_v1[31:0] + cfg_m10;
       perf_skip<=perf_skip+a_cbeats;
       aff_state<=AFF_ADVANCE;
      end else aff_state<= (aff_dst_read && !a_have_dst) ? AFF_ARD_AR : AFF_WA;
     end
     AFF_ARD_AR: if(m_arready) aff_state<=AFF_ARD_RD;
     AFF_ARD_RD: if(m_rvalid) begin
      if(m_rresp!=0) begin error_code<=2; state<=FIN_ERR; end
      else if(m_rlast) begin a_bin<=0; aff_state<=AFF_WA; end
      else a_bin<=a_bin+1;
     end
     AFF_WA: begin
      if(perf_enable[2] && aff_dst_read && !(a_last_chunk_w && a_last_row_w) &&
         pf_state==0 && !pf_valid) begin
       pf_addr<=pf_next_addr; pf_beats<=pf_next_beats; pf_index<=0;
       pf_buf<=~a_dbuf; pf_state<=1;
      end
      if(m_awready) aff_state<=AFF_WD1;
     end
     AFF_WD1: if(op_out_valid && m_wready && op_out_last) aff_state<=AFF_WB;
     AFF_WB: if(m_bvalid && !active_rect) begin
      if(m_bresp!=0) begin error_code<=3; state<=FIN_ERR; end
      else aff_state<=AFF_ADVANCE;
     end
     AFF_ADVANCE: if(pf_state==0) begin
      if(pf_error) begin error_code<=2; state<=FIN_ERR; end
      else begin
       pixels<=pixels+a_cbeats;
       if(a_last_chunk_w && a_last_row_w) begin
        state<=FIN_OK;
       end else begin
        a_col<=a_col+a_cbeats;
        a_dbuf<=~a_dbuf;
        // a_u/a_v have advanced past the last accepted pixel (or skipped span).
        // The former implementation restarted each chunk at the row origin.
        a_urole<=a_u; a_vrole<=a_v;
        if(a_col+a_cbeats>=cfg_width) begin
         a_col<=0;
         a_y<=a_y+1;
         a_rowbase<=cfg_dst+(a_y+1)*cfg_ds;
         a_urole<=cfg_u0+cfg_m01*(a_y+1);
         a_vrole<=cfg_v0+cfg_m11*(a_y+1);
        end
       aff_state<=AFF_SETUP;
       end
      end
     end
     default: aff_state<=AFF_SETUP;
    endcase
   end
   SPWAIT: if(sp_done) begin
    perf_skip<=perf_skip+sp_skip;
    perf_overlap<=perf_overlap+sp_overlap;
    if(sp_error!=0) begin error_code<=sp_error;state<=FIN_ERR;end
    else begin pixels<=pixels+cfg_width*cfg_height;state<=FIN_OK;end
   end
   BGWAIT: if(bg_done) begin
    if(bg_error!=0) begin error_code<=bg_error;state<=FIN_ERR;end
    else begin pixels<=pixels+cfg_width*cfg_height;state<=FIN_OK;end
   end
   QF_AR: if(m_arready) begin qleft<=qbeats;state<=QF_RD;end
   QF_RD: if(m_rvalid) begin
    if(dbeat<20) dregs[dbeat]<=m_rdata;
    qleft<=qleft-1'b1;dbeat<=dbeat+1'b1;
    if(m_rresp!=0 || (m_rlast!=(qleft==1))) qerror<=1;
    if(m_rlast) begin
     if(qerror || m_rresp!=0 || qleft!=1) begin error_code<=4;state<=FIN_ERR;end
     else state<=dbeat==19 ? QLOAD : QF_AR;
    end
   end
   QLOAD: begin
`ifdef AFFDBG
    $display("QLOAD t=%0t op=%0d src=%h dst=%h w=%0d h=%0d ss=%0d ds=%0d color=%h afop=%0d",
      $time, dregs[0][7:0], dregs[1], dregs[2], dregs[3], dregs[4], dregs[5], dregs[6], dregs[7], dregs[18][2:0]);
`endif
    cfg_op<=dregs[0][7:0];
    cfg_src<=dregs[1]; cfg_dst<=dregs[2];
    cfg_width<=dregs[3]; cfg_height<=dregs[4];
    cfg_ss<=dregs[5]; cfg_ds<=dregs[6];
    cfg_color<=dregs[7]; cfg_key<=dregs[8]; cfg_alpha<=dregs[9][7:0];
    cfg_m00<=dregs[10]; cfg_m01<=dregs[11]; cfg_m10<=dregs[12]; cfg_m11<=dregs[13];
    cfg_u0<=dregs[14]; cfg_v0<=dregs[15];
    cfg_sw<=dregs[16]; cfg_sh<=dregs[17]; cfg_afop<=dregs[18][2:0];
    cfg_flags<=dregs[19];
    state<=CHECK_MUL;
   end
   FIN_OK: begin
     cnt_batch<=cnt_batch+1;
    dbeat<=0;qerror<=0;
    done<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=PEND_CHK; end
     else state<=QF_AR;
    end else state<=PEND_CHK;
   end
   FIN_ERR: begin
     cnt_batch<=cnt_batch+1;
    dbeat<=0;qerror<=0;
    done<=1; error<=1;
    if(in_queue) begin
     desc_done<=desc_done+1; desc_idx<=desc_idx+1;
     if(desc_idx+1>=qf_count) begin in_queue<=0; state<=PEND_CHK; end
     else begin error<=0; state<=QF_AR; end
    end else state<=PEND_CHK;
   end
   // 一批结束：若门铃期间有新批排队，就地启动（否则回 IDLE）
   PEND_CHK: begin
    if(pend_v) begin
     cnt_pend_run<=cnt_pend_run+1;
     pend_v<=1'b0;
     tex_valid<=0; large_valid<=0; tex_replace<=0;   // 新批开始：清纹理缓存标签
     qf_base<=pend_base; qf_count<=pend_count;
     desc_idx<=0; in_queue<=1;
     done<=0; error<=0; error_code<=0; pixels<=0; cycles<=0;
     sequence_id<=sequence_id+1;
     dbeat<=0; qerror<=0;
     state<=QF_AR;
    end else state<=IDLE;
   end
   IDLE: ; // keep the start-write assignment to state when idle
   default: state<=IDLE;
  endcase

  // ---- rect write engine (independent, overlaps reads) ----
  case(w_state)
   W_IDLE: if(b_valid[w_buf]) begin
    b_valid[w_buf]<=1'b0; b_busy[w_buf]<=1'b1;
    w_beats<=b_beats[w_buf]; w_dst<=b_dst[w_buf]; w_last<=b_last[w_buf];
    w_index<=0; w_state<=W_WA;
   end
   W_WA: if(m_awready) begin w_index<=0; w_state<=W_WD; end
   W_WD: begin
    if(op_in_valid && op_in_ready) w_index<=w_index+1;
    if(op_out_valid && m_wready && op_out_last) w_state<=W_WB;
   end
   W_WB: if(m_bvalid && active_rect) begin
    b_busy[w_buf]<=1'b0;
    if(m_bresp!=0) begin error_code<=3; state<=FIN_ERR; end
    else begin
     pixels<=pixels+w_beats; wr_blocks<=wr_blocks+1;
     if(w_last) state<=FIN_OK;
     else begin w_buf<=~w_buf; w_state<=W_IDLE; end
    end
   end
   default: w_state<=W_IDLE;
  endcase

  // ---- affine stepping: advance source coordinates on accepted inputs ----
  case(pf_state)
   1: if(m_arready) pf_state<=2;
   2: if(m_rvalid) begin
    if(m_rresp!=0 || (m_rlast!=(pf_index==pf_beats-1))) pf_error<=1;
    if(m_rlast) begin pf_state<=0; pf_valid<=1; end
    else pf_index<=pf_index+1;
   end
   default: ;
  endcase
  if((aff_state==AFF_WD1) && a_in_fire) begin
   a_u<=a_u_n;
   a_v<=a_v_n;
   a_bin<=a_bin+1;
   a_sidx<= aff_n_ok ? aff_n_idx : a_sidx;
  end
 end
end
endmodule
