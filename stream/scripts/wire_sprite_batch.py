#!/usr/bin/env python3
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
p = ROOT / "stream/scripts/gen_top_w2.py"
t = p.read_text()
if "u_sprite_batch" in t:
    print("already wired")
else:
    insert = """wire [31:0] sb_prdata; wire sb_ready, sb_error, sb_cv;
wire [31:0] sb_cd;
sprite_batch #(.NSPR(32),.NCELL(32)) u_sprite_batch (
 .clk(user_clk), .reset(soc_reset),
 .paddr(apb_paddr[7:0]), .psel(apb_psel && (apb_paddr[15:8]==8'h09)),
 .penable(apb_penable), .pwrite(apb_pwrite), .pwdata(apb_pwdata),
 .prdata(sb_prdata), .pready(sb_ready), .pslverr(sb_error),
 .cmd_valid(sb_cv), .cmd_data(sb_cd), .cmd_ready(1'b1)
);
irq_ctrl u_irq_max ("""
    t = t.replace("irq_ctrl u_irq_max (", insert, 1)
    t = t.replace(
        "assign apb_prdata=bu_select ? bu_prdata :",
        "assign apb_prdata=(apb_paddr[15:8]==8'h09) ? sb_prdata : bu_select ? bu_prdata :",
        1,
    )
    p.write_text(t)
    print("wired", "u_sprite_batch" in p.read_text())

p = ROOT / "stream/scripts/gen_xml_w2.py"
t = p.read_text()
if "sprite_batch" not in t:
    t = t.replace(
        "'rtl/bullet_unit.v',",
        "'rtl/bullet_unit.v',\n    'rtl/sprite_batch.v',\n    'rtl/d2_trig_rom.v',",
        1,
    )
    p.write_text(t)
print("xml", "sprite_batch" in p.read_text())
