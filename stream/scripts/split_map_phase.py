#!/usr/bin/env python3
from pathlib import Path

p = Path(__file__).resolve().parent.parent / "rtl/sprite_batch.v"
t = p.read_text()
start = t.find("        4'd6: begin\n          begin : mapu")
if start < 0:
    raise SystemExit("mapu block not found")
end = t.find("        4'd7: begin", start)
if end < 0:
    end = t.find("        default:", start)
new = """        4'd6: begin
          mx0 <= 80 + (((x0*3)+3) >>> 2);
          my0 <= ((y0*3)+3) >>> 2;
          mx1 <= 80 + ((((x0+bw)*3)+3) >>> 2);
          my1 <= (((y0+bh)*3)+3) >>> 2;
          phase <= 4'd7;
        end
        4'd7: begin
          begin : mapu
            reg signed [31:0] mw, mh, dx, dy;
            mw = mx1-mx0; mh = my1-my0;
            if (mw<=0 || mh<=0) begin
              rd_i <= rd_i + 1'b1; phase <= 4'd0;
            end else begin
              dx = (mx0-80)*4 - x0*3;
              dy = my0*4 - y0*3;
              u0f = 0; v0f = 0;
              x0f = mx0; y0f = my0; bw = mw; bh = mh;
              du_r = mul16(ia, 32'sd4);
              ru_r = mul16(ib, 32'sd4);
              dv_r = mul16(ic, 32'sd4);
              rv_r = mul16(id, 32'sd4);
              phase <= 4'd8;
            end
          end
        end
"""
t = t[:start] + new + t[end:]
t = t.replace("reg signed [31:0] u0f, v0f, du_r, ru_r, dv_r, rv_r;",
              "reg signed [31:0] u0f, v0f, du_r, ru_r, dv_r, rv_r;\n  reg signed [31:0] mx0, my0, mx1, my1;")
# emit was 4'd6 -> now 4'd8
t = t.replace("        4'd6: begin\n          if (cmd_ready) begin", "        4'd8: begin\n          if (cmd_ready) begin")
p.write_text(t)
print("map split ok")
