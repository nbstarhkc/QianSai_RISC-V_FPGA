#!/usr/bin/env python3
"""Write stream/riscv_hdmi_w2.xml — Efinity project with 64-bit write path.

File paths are relative to the repository root (efx_run is invoked from there).
Unchanged DDR/video/USB sources stay on main-tree rtl/; only the blit write
path and top are stream copies.
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DST = ROOT / 'stream/riscv_hdmi_w2.xml'
PERI_SRC = ROOT / 'riscv_hdmi.peri.xml'
PERI_DST = ROOT / 'stream/riscv_hdmi_w2.peri.xml'

# Paths are relative to stream/ (the directory that holds this XML).
DESIGN = [
    'rtl/blit_queue_w2.v',
    'rtl/axi_bridge_w2.v',
    'rtl/sprite_batch.v',
    'rtl/sp_cfu.v',
    'rtl/d2_trig_rom.v',
    'rtl/ddr3_example_top_w2.v',
    '../rtl/math_accel.v',
    '../rtl/ddr3_controller/ddr3_parameter.vh',
    '../rtl/ddr3_controller/ddr3_top.v',
    '../rtl/ddr3_controller/local_bus_ctl/local_bus_ctl.v',
    '../rtl/ddr3_controller/memory_bus_ctl/memory_bus_ctl.v',
    '../rtl/ddr3_controller/axi4_bus_ctl/axi4_bus_ctl.v',
    '../rtl/ddr3_controller/phy_ctl/ddr_mpr_rdlvl.v',
    '../rtl/ddr3_controller/phy_ctl/ddr_phy_if.v',
    '../rtl/ddr3_controller/phy_ctl/phy_ctl.v',
    '../rtl/ddr3_controller/phy_ctl/ddr_phy_wrcal.v',
    '../rtl/ddr3_controller/phy_ctl/ddr_phy_rdlvl_dqs.v',
    '../rtl/ddr3_controller/phy_ctl/ddr_calibration_ini.v',
    '../rtl/ddr3_controller/phy_ctl/ddr_phy_wrlvl.v',
    '../rtl/common/simple_dual_port_ram.v',
    '../rtl/ddr3_controller/common/efx_fifo_v2.3/efx_fifo_wrapper.v',
    '../rtl/ddr3_controller/lb2_axi_clk.v',
    '../rtl/video_scanout.v',
    '../rtl/axi_read_mux.v',
    '../rtl/hdmi/dvi_encoder.v',
    '../rtl/hdmi/encode.v',
    '../rtl/usb_gamepad_host.v',
    '../rtl/usb_gamepad_auto.v',
    '../rtl/usb_host_reg_io.v',
    '../rtl/usb_gamepad_snapshot.v',
    '../rtl/usb_gamepad_outbox.v',
    '../rtl/apb_usb_cdc.v',
    '../vendor/core_usb_host/src_v/usbh_host.v',
    '../vendor/core_usb_host/src_v/usbh_sie.v',
    '../vendor/core_usb_host/src_v/usbh_fifo.v',
    '../vendor/core_usb_host/src_v/usbh_crc16.v',
    '../vendor/core_usb_host/src_v/usbh_crc5.v',
    '../vendor/core_usb_fs_phy/src_v/usb_fs_phy.v',
]

files = '\n'.join(
    f'        <efx:design_file name="{n}" version="default" library="default" />'
    for n in DESIGN
)

xml = f'''<efx:project xmlns:efx="http://www.efinixinc.com/enf_proj" xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance" name="riscv_hdmi" description="stream 64-bit pair write" sw_version="2026.1.132.4.5" xsi:schemaLocation="http://www.efinixinc.com/enf_proj enf_proj.xsd">
    <efx:device_info>
        <efx:family name="Titanium" />
        <efx:device name="Ti60F225" />
        <efx:timing_model name="I3" />
    </efx:device_info>
    <efx:design_info def_veri_version="verilog_2k" def_vhdl_version="vhdl_2008" unified_flow="false" partition_interface_allowed_off_perimeter="true">
        <efx:top_module name="ddr3_example_top" />
{files}
        <efx:top_vhdl_arch name="" />
        <efx:msg_config name="" />
        <efx:partition_definitions name="" />
        <efx:partition_interface_assignments name="" />
    </efx:design_info>
    <efx:interface_info>
        <efx:default_peri_file name="../riscv_hdmi.peri.xml" />
        <efx:peri_file name="../riscv_hdmi.peri.xml" />
    </efx:interface_info>
    <efx:constraint_info>
        <efx:sdc_file name="riscv_hdmi.sdc" />
        <efx:inter_file name="" />
    </efx:constraint_info>
    <efx:sim_info />
    <efx:misc_info />
    <efx:ooc_info />
    <efx:ip_info>
        <efx:ip instance_name="soc" path="../ip/soc/settings.json" ooc="false">
            <efx:ip_src_file name="soc.v" />
        </efx:ip>
    </efx:ip_info>
    <efx:synthesis tool_name="efx_map">
        <efx:param name="work_dir" value="work_syn_w2" value_type="e_string" />
        <efx:param name="write_efx_verilog" value="on" value_type="e_bool" />
        <efx:param name="allow-const-ram-index" value="0" value_type="e_option" />
        <efx:param name="blackbox-error" value="1" value_type="e_option" />
        <efx:param name="blast_const_operand_adders" value="1" value_type="e_option" />
        <efx:param name="bram_output_regs_packing" value="1" value_type="e_option" />
        <efx:param name="create-onehot-fsms" value="0" value_type="e_option" />
        <efx:param name="fanout-limit" value="0" value_type="e_integer" />
        <efx:param name="hdl-compile-unit" value="1" value_type="e_option" />
        <efx:param name="infer-clk-enable" value="3" value_type="e_option" />
        <efx:param name="infer-sync-set-reset" value="1" value_type="e_option" />
        <efx:param name="max_ram" value="-1" value_type="e_integer" />
        <efx:param name="max_mult" value="-1" value_type="e_integer" />
        <efx:param name="min-sr-fanout" value="0" value_type="e_integer" />
        <efx:param name="min-ce-fanout" value="0" value_type="e_integer" />
        <efx:param name="mult-decomp-retime" value="0" value_type="e_option" />
        <efx:param name="mode" value="speed" value_type="e_option" />
        <efx:param name="operator-sharing" value="1" value_type="e_option" />
        <efx:param name="max_mult" value="-1" value_type="e_integer" />
        <efx:param name="optimize-adder-tree" value="0" value_type="e_option" />
        <efx:param name="optimize-zero-init-rom" value="1" value_type="e_option" />
        <efx:param name="retiming" value="1" value_type="e_option" />
        <efx:param name="seq_opt" value="1" value_type="e_option" />
        <efx:param name="seq-opt-sync-only" value="0" value_type="e_option" />
        <efx:param name="dsp-input-regs-packing" value="1" value_type="e_option" />
        <efx:param name="dsp-output-regs-packing" value="1" value_type="e_option" />
        <efx:param name="dsp-mac-packing" value="1" value_type="e_option" />
        <efx:param name="insert-carry-skip" value="0" value_type="e_option" />
        <efx:param name="pack-luts-to-comb4" value="0" value_type="e_option" />
        <efx:param name="mult-auto-pipeline" value="0" value_type="e_option" />
        <efx:param name="use-logic-for-small-mem" value="64" value_type="e_integer" />
        <efx:param name="use-logic-for-small-rom" value="64" value_type="e_integer" />
        <efx:param name="bram-push-tco-outreg" value="0" value_type="e_option" />
        <efx:param name="hdl-loop-limit" value="20000" value_type="e_integer" />
        <efx:param name="enable-mark-debug" value="0" value_type="e_option" />
        <efx:param name="max-bit-blast-mem-size" value="10240" value_type="e_integer" />
        <efx:param name="peri-syn-instantiation" value="0" value_type="e_option" />
        <efx:param name="peri-syn-inference" value="0" value_type="e_option" />
        <efx:param name="ram-decomp-mode" value="0" value_type="e_option" />
        <efx:param name="max_threads" value="-1" value_type="e_integer" />
        <efx:param name="include" value="../ip/soc" value_type="e_string" />
        <efx:param name="suppress_info_msgs" value="off" value_type="e_bool" />
        <efx:param name="suppress_warning_msgs" value="off" value_type="e_bool" />
    </efx:synthesis>
    <efx:place_and_route tool_name="efx_pnr">
        <efx:param name="work_dir" value="work_pnr_w2" value_type="e_string" />
        <efx:param name="verbose" value="off" value_type="e_bool" />
        <efx:param name="seed" value="1" value_type="e_integer" />
        <efx:param name="placer_effort_level" value="2" value_type="e_option" />
        <efx:param name="optimization_level" value="CONGESTION_2" value_type="e_string" />
        <efx:param name="max_threads" value="-1" value_type="e_integer" />
        <efx:param name="beneficial_skew" value="on" value_type="e_option" />
        <efx:param name="print_critical_path" value="10" value_type="e_integer" />
        <efx:param name="classic_flow" value="off" value_type="e_noarg" />
        <efx:param name="suppress_info_msgs" value="off" value_type="e_bool" />
        <efx:param name="suppress_warning_msgs" value="off" value_type="e_bool" />
    </efx:place_and_route>
    <efx:bitstream_generation tool_name="efx_pgm">
        <efx:param name="mode" value="active" value_type="e_option" />
        <efx:param name="width" value="1" value_type="e_option" />
        <efx:param name="enable_roms" value="smart" value_type="e_option" />
        <efx:param name="spi_low_power_mode" value="on" value_type="e_bool" />
        <efx:param name="io_weak_pullup" value="on" value_type="e_bool" />
        <efx:param name="oscillator_clock_divider" value="DIV8" value_type="e_option" />
        <efx:param name="bitstream_compression" value="on" value_type="e_bool" />
        <efx:param name="enable_external_master_clock" value="off" value_type="e_bool" />
        <efx:param name="active_capture_clk_edge" value="negedge" value_type="e_option" />
        <efx:param name="jtag_usercode" value="0xFFFFFFFF" value_type="e_string" />
        <efx:param name="release_tri_then_reset" value="on" value_type="e_bool" />
        <efx:param name="four_byte_addressing" value="off" value_type="e_bool" />
        <efx:param name="generate_bit" value="on" value_type="e_bool" />
        <efx:param name="generate_bitbin" value="off" value_type="e_bool" />
        <efx:param name="generate_hex" value="on" value_type="e_bool" />
        <efx:param name="generate_hexbin" value="off" value_type="e_bool" />
        <efx:param name="cold_boot" value="off" value_type="e_bool" />
        <efx:param name="cascade" value="off" value_type="e_option" />
    </efx:bitstream_generation>
    <efx:debugger>
        <efx:param name="work_dir" value="work_dbg_w2" value_type="e_string" />
        <efx:param name="auto_instantiation" value="off" value_type="e_bool" />
        <efx:param name="profile" value="debug_profile.wizard.json" value_type="e_string" />
    </efx:debugger>
    <efx:security>
        <efx:param name="randomize_iv_value" value="on" value_type="e_bool" />
        <efx:param name="enable_bitstream_encrypt" value="off" value_type="e_bool" />
        <efx:param name="enable_bitstream_auth" value="off" value_type="e_bool" />
        <efx:param name="encryption_key_file" value="NONE" value_type="e_string" />
        <efx:param name="auth_key_file" value="NONE" value_type="e_string" />
    </efx:security>
</efx:project>
'''

DST.write_text(xml, encoding='utf-8')
print(f'wrote {DST}')
