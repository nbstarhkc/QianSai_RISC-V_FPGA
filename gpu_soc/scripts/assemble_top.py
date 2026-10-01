"""Assemble gpu_soc/rtl/soc_top.v from the copied old top-level.

Extracts ONLY the infrastructure segments (module header/ports, reset/clock,
ddr3_top instantiation, video+dvi) and writes a new lean top:
CPU(VexRiscv) + DDR3 + UART/GPIO/JTAG + scanout/DVI. No engine, no coprocessors.

Run: python scripts/assemble_top.py
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / 'rtl' / 'soc_top.v'
src = SRC.read_text(encoding='utf-8').splitlines(keepends=True)


def seg(a, b):
    return ''.join(src[a - 1:b])


HEAD = """// soc_top.v -- gpu_soc P1 skeleton top level
// CPU (VexRiscv, single-precision FPU, 16KB 4-way D-cache) + DDR3 + UART/GPIO/JTAG
// + scanout/DVI. No render engine, no coprocessors (added in P2/P3).
// Infrastructure segments extracted from the verified ddr3_example_top.v.
`define Efinity_Debug
`include "ddr3_controller/ddr3_parameter.vh"

"""

MOD = seg(28, 215)    # module declaration + parameters + ports
RST = seg(216, 283)   # reset / clock
DDR = seg(284, 389)   # ddr3_top instantiation
VID = seg(896, 927)   # video_scanout + dvi_encoder + endmodule

# Rename the DDR3 slave port signals so they can be tied to the SoC master.
DDR_SIGS = ('awid', 'awaddr', 'awlen', 'awsize', 'awburst', 'awlock', 'awcache', 'awprot',
            'awvalid', 'awready', 'wdata', 'wstrb', 'wlast', 'wvalid', 'wready',
            'bid', 'bresp', 'bvalid', 'bready', 'arid', 'araddr', 'arlen', 'arsize',
            'arburst', 'arlock', 'arcache', 'arprot', 'arvalid', 'arready',
            'rid', 'rdata', 'rresp', 'rlast', 'rvalid', 'rready')
# Rename ONLY the connected signal (the argument), not the port name:
#   .s_axi_awid (s_axi_awid)  ->  .s_axi_awid (ddr_awid)
for n in DDR_SIGS:
    DDR = DDR.replace('(s_axi_' + n, '(ddr_' + n)

WIDTHS = {
    'awid': '[7:0]', 'awaddr': '[31:0]', 'awlen': '[7:0]', 'awsize': '[2:0]',
    'awburst': '[1:0]', 'awlock': '', 'awcache': '[3:0]', 'awprot': '[2:0]',
    'awvalid': '', 'awready': '', 'wdata': '[127:0]', 'wstrb': '[15:0]',
    'wlast': '', 'wvalid': '', 'wready': '', 'bid': '[7:0]', 'bresp': '[1:0]',
    'bvalid': '', 'bready': '', 'arid': '[7:0]', 'araddr': '[31:0]', 'arlen': '[7:0]',
    'arsize': '[2:0]', 'arburst': '[1:0]', 'arlock': '', 'arcache': '[3:0]',
    'arprot': '[2:0]', 'arvalid': '', 'arready': '', 'rid': '[7:0]', 'rdata': '[127:0]',
    'rresp': '[1:0]', 'rlast': '', 'rvalid': '', 'rready': '',
}
DDR_DECL = "\n// ---- DDR3 slave port, tied straight to the SoC io_ddrMasters_0 ----\n"
for n in DDR_SIGS:
    w = WIDTHS[n]
    DDR_DECL += ("wire %s ddr_%s;\n" % (w, n)).replace('  ', ' ')

SOC = """
//***************************************************************************
// Topology (verified against the generated SoC's port directions):
//   io_ddrA_*         = the SoC's DDR MASTER  -> DDR3 controller s_axi_*
//   io_ddrMasters_0_* = the SoC's DDR SLAVE   <- external masters (scanout)
//***************************************************************************
wire soc_reset;
wire [3:0] gpio_inputs = {1'b1, key_i};   /* KEY1..KEY3 -> SoC GPIO0, bit3 tied high */
wire [15:0] apb_paddr;
wire [31:0] apb_pwdata, apb_prdata;
wire apb_psel, apb_penable, apb_pready, apb_pwrite, apb_pslverror;
wire dma_irq;


// Scanout read master (feeds the SoC's io_ddrMasters_0 slave port)
wire [31:0]  video_araddr;
wire [7:0]   video_arlen;
wire [2:0]   video_arsize;
wire         video_arvalid, video_arready;
wire [127:0] video_rdata;
wire [1:0]   video_rresp;
wire         video_rlast, video_rvalid, video_rready;
wire [31:0]  video_prdata;
wire         video_error;
wire video_select = apb_paddr[15:8]==8'h01;

soc u_sapphire_soc(
    .userInterruptA(dma_irq),
    .axiA_awready(1'b0), .axiA_wready(1'b0), .axiA_bvalid(1'b0), .axiA_bid(8'b0), .axiA_bresp(2'b0),
    .axiA_arready(1'b0), .axiA_rvalid(1'b0), .axiA_rdata(32'b0), .axiA_rid(8'b0), .axiA_rresp(2'b0), .axiA_rlast(1'b0), .axiAInterrupt(1'b0),
    .io_ddrMasters_0_clk(user_clk),
    // ---- external master port: scanout reads the framebuffer ----
    .io_ddrMasters_0_aw_payload_prot(3'b0), .io_ddrMasters_0_aw_payload_qos(4'b0),
    .io_ddrMasters_0_aw_payload_cache(4'b0), .io_ddrMasters_0_aw_payload_lock(1'b0),
    .io_ddrMasters_0_aw_payload_burst(2'b01), .io_ddrMasters_0_aw_payload_size(3'd4),
    .io_ddrMasters_0_aw_payload_region(4'b0), .io_ddrMasters_0_aw_payload_id(4'b0),
    .io_ddrMasters_0_aw_payload_addr(32'b0), .io_ddrMasters_0_aw_payload_len(8'd0),
    .io_ddrMasters_0_aw_valid(1'b0), .io_ddrMasters_0_aw_ready(),
    .io_ddrMasters_0_w_payload_data(128'b0), .io_ddrMasters_0_w_payload_strb(16'hffff),
    .io_ddrMasters_0_w_payload_last(1'b1), .io_ddrMasters_0_w_valid(1'b0), .io_ddrMasters_0_w_ready(),
    .io_ddrMasters_0_b_payload_resp(), .io_ddrMasters_0_b_valid(), .io_ddrMasters_0_b_ready(1'b1),
    .io_ddrMasters_0_ar_payload_prot(3'b0), .io_ddrMasters_0_ar_payload_qos(4'b0),
    .io_ddrMasters_0_ar_payload_cache(4'b0), .io_ddrMasters_0_ar_payload_lock(1'b0),
    .io_ddrMasters_0_ar_payload_burst(2'b01), .io_ddrMasters_0_ar_payload_region(4'b0),
    .io_ddrMasters_0_ar_payload_id(4'b0),
    .io_ddrMasters_0_ar_payload_size(video_arsize), .io_ddrMasters_0_ar_payload_len(video_arlen),
    .io_ddrMasters_0_ar_payload_addr(video_araddr),
    .io_ddrMasters_0_ar_valid(video_arvalid), .io_ddrMasters_0_ar_ready(video_arready),
    .io_ddrMasters_0_r_payload_data(video_rdata), .io_ddrMasters_0_r_payload_resp(video_rresp),
    .io_ddrMasters_0_r_payload_last(video_rlast), .io_ddrMasters_0_r_payload_id(),
    .io_ddrMasters_0_r_valid(video_rvalid), .io_ddrMasters_0_r_ready(video_rready),
    // ---- SoC's own DDR master -> DDR3 controller ----
    .io_ddrA_aw_payload_prot(ddr_awprot), .io_ddrA_aw_payload_qos(4'b0),
    .io_ddrA_aw_payload_cache(ddr_awcache), .io_ddrA_aw_payload_lock(ddr_awlock),
    .io_ddrA_aw_payload_burst(ddr_awburst), .io_ddrA_aw_payload_size(ddr_awsize),
    .io_ddrA_aw_payload_region(4'b0), .io_ddrA_aw_payload_id(ddr_awid),
    .io_ddrA_aw_payload_addr(ddr_awaddr), .io_ddrA_aw_payload_len(ddr_awlen),
    .io_ddrA_aw_valid(ddr_awvalid), .io_ddrA_aw_ready(ddr_awready),
    .io_ddrA_w_payload_data(ddr_wdata), .io_ddrA_w_payload_strb(ddr_wstrb),
    .io_ddrA_w_payload_last(ddr_wlast), .io_ddrA_w_valid(ddr_wvalid), .io_ddrA_w_ready(ddr_wready),
    .io_ddrA_b_payload_resp(ddr_bresp), .io_ddrA_b_payload_id(ddr_bid),
    .io_ddrA_b_valid(ddr_bvalid), .io_ddrA_b_ready(ddr_bready),
    .io_ddrA_ar_payload_prot(ddr_arprot), .io_ddrA_ar_payload_qos(4'b0),
    .io_ddrA_ar_payload_cache(ddr_arcache), .io_ddrA_ar_payload_lock(ddr_arlock),
    .io_ddrA_ar_payload_burst(ddr_arburst), .io_ddrA_ar_payload_size(ddr_arsize),
    .io_ddrA_ar_payload_region(4'b0), .io_ddrA_ar_payload_id(ddr_arid),
    .io_ddrA_ar_payload_addr(ddr_araddr), .io_ddrA_ar_payload_len(ddr_arlen),
    .io_ddrA_ar_valid(ddr_arvalid), .io_ddrA_ar_ready(ddr_arready),
    .io_ddrA_r_payload_data(ddr_rdata), .io_ddrA_r_payload_resp(ddr_rresp),
    .io_ddrA_r_payload_last(ddr_rlast), .io_ddrA_r_payload_id(ddr_rid),
    .io_ddrA_r_valid(ddr_rvalid), .io_ddrA_r_ready(ddr_rready),

    .io_asyncReset(!sys_rst),
    .io_systemClk(user_clk),
    .system_uart_0_io_txd(system_uart_0_io_txd),
    .system_uart_0_io_rxd(system_uart_0_io_rxd),
    .io_memoryClk(user_clk),
    .io_memoryReset(),
    .io_systemReset(soc_reset),
    .system_spi_0_io_sclk_write(system_spi_0_io_sclk_write),
    .system_spi_0_io_data_0_writeEnable(system_spi_0_io_data_0_OE),
    .system_spi_0_io_data_0_read(system_spi_0_io_data_0_IN),
    .system_spi_0_io_data_0_write(system_spi_0_io_data_0_OUT),
    .system_spi_0_io_data_1_writeEnable(system_spi_0_io_data_1_OE),
    .system_spi_0_io_data_1_read(system_spi_0_io_data_1_IN),
    .system_spi_0_io_data_1_write(system_spi_0_io_data_1_OUT),
    .system_spi_0_io_data_2_writeEnable(), .system_spi_0_io_data_2_read(1'b0), .system_spi_0_io_data_2_write(),
    .system_spi_0_io_data_3_writeEnable(), .system_spi_0_io_data_3_read(1'b0), .system_spi_0_io_data_3_write(),
    .system_spi_0_io_ss(system_spi_0_io_ss),
    .io_apbSlave_0_PADDR(apb_paddr), .io_apbSlave_0_PSEL(apb_psel), .io_apbSlave_0_PENABLE(apb_penable),
    .io_apbSlave_0_PREADY(apb_pready), .io_apbSlave_0_PWRITE(apb_pwrite), .io_apbSlave_0_PWDATA(apb_pwdata),
    .io_apbSlave_0_PRDATA(apb_prdata), .io_apbSlave_0_PSLVERROR(apb_pslverror),
    .system_gpio_0_io_write(soc_gpio_OUT), .system_gpio_0_io_read(gpio_inputs),
    .system_gpio_0_io_writeEnable(soc_gpio_OE),
    .jtagCtrl_tck(jtag_inst1_TCK), .jtagCtrl_tdi(jtag_inst1_TDI), .jtagCtrl_tdo(jtag_inst1_TDO),
    .jtagCtrl_enable(jtag_inst1_SEL), .jtagCtrl_capture(jtag_inst1_CAPTURE),
    .jtagCtrl_shift(jtag_inst1_SHIFT), .jtagCtrl_update(jtag_inst1_UPDATE),
    .jtagCtrl_reset(jtag_inst1_RESET)
);
assign apb_pready    = 1'b1;
assign apb_prdata    = video_prdata;
assign apb_pslverror = 1'b0;

"""

out = HEAD + MOD + RST + DDR_DECL + DDR + SOC + VID
SRC.write_text(out, encoding='utf-8')
print('soc_top.v written:', len(out.splitlines()), 'lines')
