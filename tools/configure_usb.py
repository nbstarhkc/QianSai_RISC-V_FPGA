"""Add the autonomous USB Full-Speed gamepad host to the riscv_hdmi project.

The board files come from the collaborator's ``feature/usb-gamepad`` branch
(commit d37fbb1). That branch builds its own ``usb_gamepad`` project; this tool
merges the same three things into ours and is safe to re-run:

* ``riscv_hdmi.xml``     - add the USB RTL and vendor core design files
* ``riscv_hdmi.peri.xml``- add D+/D- GPIOs and the 48 MHz USB PLL
* ``riscv_hdmi.sdc``     - add the USB clock domain and I/O constraints

The APB window is deliberately 0xF8100400 (page 8'h04), not the 0xF8100200 of
the standalone project: page 8'h02 is the PER1 performance monitor and 8'h03 is
the math accelerator in this SoC.
"""
from copy import deepcopy
from pathlib import Path
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
EFX = "http://www.efinixinc.com/enf_proj"
PT = "http://www.efinixinc.com/peri_design_db"
ET.register_namespace("efx", EFX)
ET.register_namespace("efxpt", PT)
ET.register_namespace("xsi", "http://www.w3.org/2001/XMLSchema-instance")

USB_RTL = [
    "rtl/usb_gamepad_host.v", "rtl/usb_gamepad_auto.v", "rtl/usb_host_reg_io.v",
    "rtl/usb_gamepad_snapshot.v", "rtl/apb_usb_cdc.v",
    "vendor/core_usb_host/src_v/usbh_host.v",
    "vendor/core_usb_host/src_v/usbh_sie.v",
    "vendor/core_usb_host/src_v/usbh_fifo.v",
    "vendor/core_usb_host/src_v/usbh_crc16.v",
    "vendor/core_usb_host/src_v/usbh_crc5.v",
    "vendor/core_usb_fs_phy/src_v/usb_fs_phy.v",
]
USB_PINS = [("usb_dp", "GPIOL_11"), ("usb_dm", "GPIOL_09")]
SDC_MARKER = "# --- FPGA USB Full-Speed gamepad host ---"
SDC_TEXT = f"""{SDC_MARKER}
create_clock -period 20.833 -name usb_clk48 [get_ports {{usb_clk48}}]
set_clock_groups -asynchronous -group {{usb_clk48}}
set_false_path -from [get_ports {{usb_dp_in usb_dm_in usb_locked}}]
set_output_delay -clock usb_clk48 -max 5.000 [get_ports {{usb_dp_out usb_dm_out usb_dp_oe usb_dm_oe}}]
set_output_delay -clock usb_clk48 -min 0.000 [get_ports {{usb_dp_out usb_dm_out usb_dp_oe usb_dm_oe}}]
"""


def save(tree, name):
    ET.indent(tree, space="    ")
    tree.write(ROOT / name, encoding="utf-8", xml_declaration=True)
    print("updated", name)


def render(node, indent):
    """Serialise one element, indented as a child of an 8-space-deep block."""
    ET.indent(ET.ElementTree(node), space="    ")
    text = ET.tostring(node, encoding="unicode")
    # The element is spliced into a document that already declares it.
    text = text.replace(' xmlns:efxpt="http://www.efinixinc.com/peri_design_db"', "")
    return "\n".join(indent + line for line in text.splitlines()) + "\n"


def add_design_files():
    project = ET.parse(ROOT / "riscv_hdmi.xml")
    design = project.find(f"{{{EFX}}}design_info")
    present = {node.get("name") for node in design.iter(f"{{{EFX}}}design_file")}
    added = 0
    for name in USB_RTL:
        if name in present:
            continue
        index = max(i for i, n in enumerate(design)
                    if n.tag == f"{{{EFX}}}design_file") + 1
        design.insert(index, ET.Element(f"{{{EFX}}}design_file", name=name,
                                        version="default", library="default"))
        added += 1
    if added:
        save(project, "riscv_hdmi.xml")
    else:
        print("riscv_hdmi.xml already contains the USB design files")


def add_peripherals():
    """Insert the D+/D- GPIOs and the 48 MHz PLL as text.

    Re-serialising the whole hand-maintained file with ElementTree rewrites
    every line (attribute order and self-closing style), which buries a small
    change in hundreds of cosmetic diff lines. Parse only to build the new
    fragments, then splice their text in.
    """
    path = ROOT / "riscv_hdmi.peri.xml"
    text = path.read_text(encoding="utf-8")
    if 'name="usb_dp"' in text or 'name="pll_usb"' in text:
        print("riscv_hdmi.peri.xml already contains the USB pins and PLL")
        return
    peri = ET.fromstring(text)
    gpios = peri.find(f"{{{PT}}}gpio_info")
    template = next(n for n in gpios if n.get("name") == "soc_gpio[0]")
    fragments = []
    for label, pin in USB_PINS:
        assert not any(n.get("gpio_def") == pin for n in gpios), pin
        node = deepcopy(template)
        node.attrib.update(name=label, gpio_def=pin, bus_name="",
                           io_standard="3.3 V LVCMOS", mode="inout")
        inp = node.find(f"{{{PT}}}input_config")
        inp.attrib.update(name=label + "_in", pull_option="weak pulldown",
                          pullup_ena_name="", dyn_delay_en_name="",
                          dyn_delay_reset_name="", dyn_delay_ctrl_name="")
        node.find(f"{{{PT}}}output_config").attrib.update(
            name=label + "_out", drive_strength="4")
        node.find(f"{{{PT}}}output_enable_config").attrib.update(
            name=label + "_oe", name_oen="")
        fragments.append(render(node, "        "))
        print("added GPIO", label, pin)
    plls = peri.find(f"{{{PT}}}pll_info")
    assert not any(n.get("pll_def") == "PLL_BL0" for n in plls)
    pll = deepcopy(next(n for n in plls if n.get("name") == "pll_hdmi"))
    pll.attrib.update(name="pll_usb", pll_def="PLL_BL0", ref_clock_name="clk_25m",
                      ref_clock_freq="25.0000", multiplier="1", pre_divider="1",
                      post_divider="1", locked_name="usb_locked")
    pll.find(f"{{{PT}}}adv_prop").set("feedback_clock_name", "usb_fb25")
    for n in list(pll):
        if n.tag == f"{{{PT}}}comp_output_clock":
            pll.remove(n)
    # 25 MHz reference x96 feedback = 2.4 GHz VCO; /50 = 48 MHz USB clock.
    for number, name, divider in [(0, "usb_fb25", 96), (1, "usb_clk48", 50)]:
        node = ET.Element(f"{{{PT}}}comp_output_clock", name=name, number=str(number),
                          out_divider=str(divider), is_dyn_phase="false",
                          phase_setting="0", is_inverted="false", conn_type="gclk")
        pll.insert(len(pll) - 1, node)
    fragments.append(render(pll, "        "))
    print("added PLL_BL0 pll_usb (48 MHz)")
    text = text.replace("    <efxpt:gpio_info>\n",
                        "    <efxpt:gpio_info>\n" + "".join(fragments[:-1]), 1)
    text = text.replace("    </efxpt:pll_info>\n",
                        fragments[-1] + "    </efxpt:pll_info>\n", 1)
    path.write_text(text, encoding="utf-8")
    print("updated riscv_hdmi.peri.xml")

def add_constraints():
    path = ROOT / "riscv_hdmi.sdc"
    text = path.read_text(encoding="ascii")
    if SDC_MARKER in text:
        print("riscv_hdmi.sdc already contains the USB constraints")
        return
    if not text.endswith("\n"):
        text += "\n"
    path.write_text(text + SDC_TEXT, encoding="ascii")
    print("updated riscv_hdmi.sdc")


if __name__ == "__main__":
    add_design_files()
    add_peripherals()
    add_constraints()
