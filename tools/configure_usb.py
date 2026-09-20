"""Generate a USB experiment project from the tracked game baseline."""
from copy import deepcopy
from pathlib import Path
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
EFX = "http://www.efinixinc.com/enf_proj"
PT = "http://www.efinixinc.com/peri_design_db"
ET.register_namespace("efx", EFX)
ET.register_namespace("efxpt", PT)
ET.register_namespace("xsi", "http://www.w3.org/2001/XMLSchema-instance")

def save(tree, name):
    ET.indent(tree, space="    ")
    tree.write(ROOT / name, encoding="utf-8", xml_declaration=True)

project = ET.parse(ROOT / "riscv_hdmi.xml")
project.getroot().set("name", "usb_gamepad")
design = project.find(f"{{{EFX}}}design_info")
for name in ["rtl/apb_usb_cdc.v", "rtl/usb_gamepad_host.v", "rtl/usb_host_reg_io.v",
             "rtl/usb_gamepad_auto.v", "rtl/usb_gamepad_snapshot.v"] + [
    p.relative_to(ROOT).as_posix()
    for repo in ["core_usb_host", "core_usb_fs_phy"]
    for p in sorted((ROOT / "vendor" / repo / "src_v").glob("*.v"))
    if p.name not in ["usbh_host_defs.v", "usb_transceiver.v"]
]:
    node = ET.Element(f"{{{EFX}}}design_file", name=name,
                      version="default", library="default")
    index = max(i for i,n in enumerate(design) if n.tag == f"{{{EFX}}}design_file") + 1
    design.insert(index, node)
for node in project.iter(f"{{{EFX}}}sdc_file"):
    node.set("name", "usb_gamepad.sdc")
for node in project.iter(f"{{{EFX}}}param"):
    if node.get("name") == "auto_instantiation":
        node.set("value", "off")
# The generated project must use the USB-specific GPIO/PLL database. Keeping
# the source project name here silently drops the D+/D- pins on regeneration.
for node in project.iter(f"{{{EFX}}}default_peri_file"):
    node.set("name", "usb_gamepad.peri.xml")
for node in project.iter(f"{{{EFX}}}peri_file"):
    node.set("name", "usb_gamepad.peri.xml")
save(project, "usb_gamepad.xml")

peri = ET.parse(ROOT / "riscv_hdmi.peri.xml")
peri.getroot().set("name", "usb_gamepad")
gpios = peri.find(f"{{{PT}}}gpio_info")
template = next(n for n in gpios if n.get("name") == "soc_gpio[0]")
for label, pin in [("usb_dp", "GPIOL_11"), ("usb_dm", "GPIOL_09")]:
    assert not any(n.get("gpio_def") == pin for n in gpios), pin
    node = deepcopy(template)
    node.attrib.update(name=label, gpio_def=pin, bus_name="")
    inp = node.find(f"{{{PT}}}input_config")
    inp.attrib.update(name=label+"_in", pull_option="weak pulldown",
                      pullup_ena_name="", dyn_delay_en_name="",
                      dyn_delay_reset_name="", dyn_delay_ctrl_name="")
    node.find(f"{{{PT}}}output_config").set("name", label+"_out")
    node.find(f"{{{PT}}}output_enable_config").attrib.update(
        name=label+"_oe", name_oen="")
    gpios.insert(0, node)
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
for number, name, divider in [(0,"usb_fb25",96),(1,"usb_clk48",50)]:
    node = ET.Element(f"{{{PT}}}comp_output_clock", name=name, number=str(number),
                      out_divider=str(divider), is_dyn_phase="false", phase_setting="0",
                      is_inverted="false", conn_type="gclk")
    pll.insert(len(pll)-1, node)
plls.append(pll)
save(peri, "usb_gamepad.peri.xml")
(ROOT / "usb_gamepad.sdc").write_text(
    (ROOT / "riscv_hdmi.sdc").read_text() +
    "\ncreate_clock -period 20.833 -name usb_clk48 [get_ports {usb_clk48}]\n"
    "set_clock_groups -asynchronous -group {usb_clk48}\n"
    "set_false_path -from [get_ports {usb_dp_in usb_dm_in usb_locked}]\n",
    encoding="ascii")
print("Generated usb_gamepad.xml, peripheral configuration and constraints")
