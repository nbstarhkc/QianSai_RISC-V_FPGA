#!/usr/bin/env python3
"""Generate stream/rtl/ddr3_example_top_w2.v from the main-tree top.

Surgical replacements only: 64-bit engine W, blit_queue_w2, axi_bridge_w2.
Main-tree rtl/ is never modified.
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'rtl/ddr3_example_top.v'
DST = ROOT / 'stream/rtl/ddr3_example_top_w2.v'

text = SRC.read_text(encoding='utf-8')
subs = [
    ('wire [31:0] dma_wdata,dma_fill_color;',
     'wire [63:0] dma_wdata; wire [31:0] dma_fill_color;'),
    # 2px/拍读：桥 e_rdata 与 blit_queue m_rdata 同宽
    ('wire [31:0] dma_rdata;', 'wire [63:0] dma_rdata;'),
    # APB 读响应寄存一拍（时序收口）：补拍内外设 psel/penable 拉低防二次访问
    ('wire apb_psel, apb_penable, apb_pready, apb_pwrite, apb_pslverror;',
     'wire apb_psel_s, apb_penable_s, apb_pready, apb_pwrite, apb_pslverror;\n'
     'wire apb_psel = apb_psel_s && !apb_rd_dly;\n'
     'wire apb_penable = apb_penable_s && !apb_rd_dly;'),
    ('    .io_apbSlave_0_PSEL                 (apb_psel                           ),',
     '    .io_apbSlave_0_PSEL                 (apb_psel_s                         ),'),
    ('    .io_apbSlave_0_PENABLE              (apb_penable                        ),',
     '    .io_apbSlave_0_PENABLE              (apb_penable_s                      ),'),
    ('wire [3:0] dma_wstrb;',
     'wire [7:0] dma_wstrb;'),
    ('blit_queue #(.FAST_FILL(1),.TILE_BUFFER(0)) u_blit_dma(',
     'blit_queue_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) u_blit_dma('),
    # sprite_batch → blit_queue staging + 背压 + op9 喂弹
    ('.f_rvalid(fq_rvalid),.f_rready(fq_rready)',
     '.f_rvalid(fq_rvalid),.f_rready(fq_rready),\n'
     '    .sb_stb_we(sb_stb_we),.sb_stb_idx(sb_stb_idx),.sb_stb_data(sb_stb_data),\n'
     '    .sb_go(sb_go),\n'
     '    .fe_we(fe_we),.fe_slot(fe_slot),.fe_data(fe_data),.fe_kick(fe_kick),\n'
     '    .sp_idle(~sb_busy)'),
    ('axi_render_target #(.FAST_FILL(1),.TILE_BUFFER(0)) u_axi_bridge(',
     'axi_bridge_w2 #(.FAST_FILL(1)) u_axi_bridge(\n'
     ' /* maxarch bullet_unit+irq wired below as u_bullet_max / u_irq_max */'),
    ('// blit engine AXI (32-bit, SIZE=2) - goes to the width bridge, not the port',
     '// blit engine AXI (64-bit pair W) - goes to axi_bridge_w2, not the port'),
    # File-relative includes: top lives at stream/rtl/, main tree is ../../rtl/.
    ('`include "ddr3_controller/ddr3_parameter.vh"',
     '`include "../../rtl/ddr3_controller/ddr3_parameter.vh"'),
    ('`include "rtl/perf_monitor.v"',
     '`include "../../rtl/perf_monitor.v"'),
    ('`include "rtl/qmath.v"',
     '`include "qmath_w2.v"   /* stream 本地：MUL 乘积级流水（组合环是 core 临界路径） */'),
    # CFU: expose custom-0 to sp_cfu (SoC generated with CustomInstruction=1)
    ('soc u_sapphire_soc(',
     'wire cfu_cmd_valid, cfu_cmd_ready, cfu_rsp_valid, cfu_rsp_ready;\n'
     'wire [9:0] cfu_fn; wire [31:0] cfu_in0, cfu_in1, cfu_out0;\n'
     'wire sp_push, sp_ready; wire signed [31:0] sp_sx, sp_sy, sp_sc, sp_inv;\n'
     'wire [9:0] sp_ang; wire [5:0] sp_cell; wire [7:0] sp_alpha;\n'
     'soc u_sapphire_soc(\n'
     '    .cpu0_customInstruction_cmd_valid(cfu_cmd_valid),\n'
     '    .cpu0_customInstruction_cmd_ready(cfu_cmd_ready),\n'
     '    .cpu0_customInstruction_function_id(cfu_fn),\n'
     '    .cpu0_customInstruction_inputs_0(cfu_in0),\n'
     '    .cpu0_customInstruction_inputs_1(cfu_in1),\n'
     '    .cpu0_customInstruction_rsp_valid(cfu_rsp_valid),\n'
     '    .cpu0_customInstruction_rsp_ready(cfu_rsp_ready),\n'
     '    .cpu0_customInstruction_outputs_0(cfu_out0),'),
    # ---- depth probe (mux 池深运行时实验，2026-10-01) ----
    # perf_read_out 3→4 位：池深运行时上限到 8，3 位会回绕使 p21 判据失真
    (' // Four outstanding bursts require three bits, including the value four.\n'
     '  // track an outstanding count rather than one pending bit: a single bit was',
     ' // Depth probe: pool cap is runtime-selectable up to 8, so four bits. Track an\n'
     '  // outstanding count rather than one pending bit: a single bit was'),
    ('reg [2:0] perf_read_out; reg perf_write_pending,perf_response_pending;',
     'reg [3:0] perf_read_out; reg perf_write_pending,perf_response_pending;'),
    ('2\'b10: perf_read_out<=perf_read_out+3\'d1;',
     '2\'b10: perf_read_out<=perf_read_out+4\'d1;'),
    ('2\'b01: perf_read_out<=perf_read_out-3\'d1;',
     '2\'b01: perf_read_out<=perf_read_out-4\'d1;'),
    ("assign perf_events[21]=(perf_read_out!=3'd0)&&!shared_rvalid;",
     "assign perf_events[21]=(perf_read_out!=4'd0)&&!shared_rvalid;"),
    # 池满事件 ev14/ev15 + depth 寄存器走线（eff_depth 公式与 mux 内部一致）。
    # blit_queue_w2 的 perf_events 是 [15:0] 输出端口，直接连 perf_events 会与
    # 顶层 assign 在 14/15 位双驱动（VERI-ERROR VDB-1000）——先收进 eng_probe。
    ('assign perf_events[16]=shared_rvalid&&shared_rready;',
     '// Depth probe observability. perf_events[14] = engine AR rejected while the\n'
     '// pool was full (NCTX=6 bridge holds up to six wide ARs; attributes the\n'
     '// remaining rwait to pool starvation). perf_events[15] = pool-full cycles.\n'
     '// Same eff_depth rule as inside the mux (0 = default 4). blit_queue_w2\n'
     '// outputs [15:0]; merge here so bits 14/15 have exactly one driver.\n'
     'wire [15:0] eng_probe;\n'
     'wire [3:0] mux_depth_cfg;\n'
     'wire [3:0] mux_cnt;\n'
     'wire [3:0] mux_eff_depth = (mux_depth_cfg==4\'d0 || mux_depth_cfg>4\'d8) ? 4\'d4 : mux_depth_cfg;\n'
     'assign perf_events[15:0] = {\n'
     ' (mux_cnt>=mux_eff_depth),\n'
     ' br_arvalid&&!br_arready&&(mux_cnt>=mux_eff_depth),\n'
     ' eng_probe[13:0]};\n'
     'assign perf_events[16]=shared_rvalid&&shared_rready;'),
    ('    .perf_events(perf_events[15:0]),',
     '    .perf_events(eng_probe[15:0]),'),
    (' .pwdata(apb_pwdata),.prdata(perf_prdata),.pready(perf_ready),.pslverror(perf_error));',
     ' .pwdata(apb_pwdata),.prdata(perf_prdata),.pready(perf_ready),.pslverror(perf_error),\n'
     ' .depth_cfg_o(mux_depth_cfg));'),
    # 主树顶层接常量 4'd0；w2 顶层接 perf 0xF0 槽（运行时可写）
    (" .depth_limit_i(4'd0),.cnt_o()  // main-tree top: legacy DEPTH=4 pool, no probe wiring",
     " .depth_limit_i(mux_depth_cfg),.cnt_o(mux_cnt)  // depth probe: perf page 0xF0 slot"),
]
for old, new in subs:
    if old not in text:
        raise SystemExit(f'gen_top_w2: pattern not found: {old!r}')
    text = text.replace(old, new, 1)

banner = (
    '// GENERATED by stream/scripts/gen_top_w2.py — do not edit by hand.\n'
    '// Source: rtl/ddr3_example_top.v with 64-bit pair write path.\n'
)
if not text.startswith('// GENERATED'):
    text = banner + text

# sprite_batch wires must exist before u_blit_dma uses them
early = (
    'wire [31:0] sb_prdata; wire sb_ready, sb_error, sb_busy;\n'
    'wire sb_stb_we; wire [4:0] sb_stb_idx; wire [31:0] sb_stb_data;\n'
    'wire sb_go;\n'
    'wire fe_we; wire [1:0] fe_slot; wire [31:0] fe_data; wire fe_kick;\n'
)
if 'sb_cv' not in text.split('u_blit_dma')[0]:
    text = text.replace(
        'blit_queue_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) u_blit_dma(',
        early + 'blit_queue_w2 #(.FAST_FILL(1),.TILE_BUFFER(0)) u_blit_dma(',
        1)

# sprite_batch + CFU only (bullet_unit / irq_ctrl 未接固件，砍掉省 XLR)
inst = '''
sp_cfu u_sp_cfu (
 .clk(user_clk), .reset(soc_reset),
 .cmd_valid(cfu_cmd_valid), .cmd_ready(cfu_cmd_ready),
 .cmd_function_id(cfu_fn), .cmd_inputs_0(cfu_in0), .cmd_inputs_1(cfu_in1),
 .rsp_valid(cfu_rsp_valid), .rsp_ready(cfu_rsp_ready), .rsp_outputs_0(cfu_out0),
 .sp_push(sp_push), .sp_sx(sp_sx), .sp_sy(sp_sy), .sp_sc(sp_sc), .sp_inv(sp_inv),
 .sp_ang(sp_ang), .sp_cell(sp_cell), .sp_alpha(sp_alpha), .sp_ready(sp_ready)
);
sprite_batch #(.NSPR(16),.NCELL(32)) u_sprite_batch (
 .clk(user_clk), .reset(soc_reset),
 .paddr(apb_paddr[7:0]), .psel(apb_psel && (apb_paddr[15:8]==8'h09)),
 .penable(apb_penable), .pwrite(apb_pwrite), .pwdata(apb_pwdata),
 .prdata(sb_prdata), .pready(sb_ready), .pslverr(sb_error),
 .sb_stb_we(sb_stb_we), .sb_stb_idx(sb_stb_idx), .sb_stb_data(sb_stb_data),
 .sb_go(sb_go),
 .fe_we(fe_we), .fe_slot(fe_slot), .fe_data(fe_data), .fe_kick(fe_kick),
 .busy(sb_busy),
 .sp_push(sp_push), .sp_sx(sp_sx), .sp_sy(sp_sy), .sp_sc(sp_sc), .sp_inv(sp_inv),
 .sp_ang(sp_ang), .sp_cell(sp_cell), .sp_alpha(sp_alpha), .sp_ready(sp_ready)
);

axi_read_mux u_read_mux('''
text = text.replace('axi_read_mux u_read_mux(', inst, 1)
# mux sprite_batch page into prdata
text = text.replace(
    'assign apb_prdata=foe_select ? foe_prdata : usb_select ? usb_prdata : math_select ? math_prdata : perf_select ? perf_prdata : video_select ? video_prdata : blit_prdata;',
    """wire [31:0] apb_prdata_mux=(apb_paddr[15:8]==8'h09) ? sb_prdata : foe_select ? foe_prdata : usb_select ? usb_prdata : math_select ? math_prdata : perf_select ? perf_prdata : video_select ? video_prdata : blit_prdata;
wire apb_pslverror_i=foe_select ? foe_error : usb_select ? usb_error : math_select ? math_error : perf_select ? perf_error : video_select ? video_error : blit_error;
wire apb_pready_i=foe_select ? foe_ready : usb_select ? usb_ready : math_select ? math_ready : video_select ? 1'b1 : perf_select ? perf_ready : blit_ready;
// APB 读响应寄存一拍（时序收口）：paddr→prdata mux→SoC rsp 是 core 临界路径之二
// （10.4ns，随布局 ±0.5ns 乱翻）。读访问插 1 个等待态，寄存 prdata/pslverr；
// 补拍内把外设 psel/penable 拉低，严格外设不会把同一访问当两次。
reg [31:0] apb_prdata_r; reg apb_pslverror_r; reg apb_rd_dly;
always @(posedge core_clk) begin
 if(apb_psel && apb_penable && !apb_pwrite && apb_pready_i && !apb_rd_dly) begin
  apb_prdata_r <= apb_prdata_mux; apb_pslverror_r <= apb_pslverror_i; apb_rd_dly <= 1'b1;
 end else if(!(apb_psel_s && apb_penable_s && !apb_pwrite)) apb_rd_dly <= 1'b0;
end
assign apb_prdata=apb_prdata_r;""",
    1)
text = text.replace(
    "assign apb_pslverror=foe_select ? foe_error : usb_select ? usb_error : math_select ? math_error : perf_select ? perf_error : video_select ? video_error : blit_error;",
    "assign apb_pslverror=apb_pwrite ? apb_pslverror_i : apb_rd_dly ? apb_pslverror_r : 1'b0;",
    1)
text = text.replace(
    "assign apb_pready=foe_select ? foe_ready : usb_select ? usb_ready : math_select ? math_ready : video_select ? 1'b1 : perf_select ? perf_ready : blit_ready;",
    "assign apb_pready=apb_pwrite ? apb_pready_i : apb_rd_dly;",
    1)
# blit must not claim 0x09xx (sprite_batch)
text = text.replace(
    '.psel(apb_psel && !video_select && !perf_select && !math_select && !usb_select && !foe_select)',
    '.psel(apb_psel && !video_select && !perf_select && !math_select && !usb_select && !foe_select && !(apb_paddr[15:8]==8\'h09))',
    1)

DST.parent.mkdir(parents=True, exist_ok=True)
DST.write_text(text, encoding='utf-8')
print(f'wrote {DST}')
