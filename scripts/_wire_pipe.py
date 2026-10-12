from pathlib import Path
p = Path('rtl/ddr3_example_top.v')
t = p.read_text(encoding='utf-8')
t = t.replace(
"wire math_select=apb_paddr[15:8]==8'h03;",
"""wire math_select=apb_paddr[15:8]==8'h03;
wire foe_select=apb_paddr[15:8]==8'h05;
wire [31:0] foe_prdata; wire foe_ready, foe_error;""")
t = t.replace(
"assign apb_prdata=usb_select ? usb_prdata : math_select ? math_prdata : perf_select ? perf_prdata : video_select ? video_prdata : blit_prdata;",
"assign apb_prdata=foe_select ? foe_prdata : usb_select ? usb_prdata : math_select ? math_prdata : perf_select ? perf_prdata : video_select ? video_prdata : blit_prdata;")
t = t.replace(
"assign apb_pslverror=usb_select ? usb_error : math_select ? math_error : perf_select ? perf_error : video_select ? video_error : blit_error;",
"assign apb_pslverror=foe_select ? foe_error : usb_select ? usb_error : math_select ? math_error : perf_select ? perf_error : video_select ? video_error : blit_error;")
t = t.replace(
"assign apb_pready=usb_select ? usb_ready : math_select ? math_ready : video_select ? 1'b1 : perf_select ? perf_ready : blit_ready;",
"assign apb_pready=foe_select ? foe_ready : usb_select ? usb_ready : math_select ? math_ready : video_select ? 1'b1 : perf_select ? perf_ready : blit_ready;")
t = t.replace(
" .psel(apb_psel && !video_select && !perf_select && !math_select && !usb_select)",
" .psel(apb_psel && !video_select && !perf_select && !math_select && !usb_select && !foe_select)")
inst = (
'`include "rtl/foe_pipe.v"\n'
'foe_pipe u_foe_pipe(\n'
' .clk(user_clk),.reset(soc_reset),\n'
' .paddr(apb_paddr[7:0]),.psel(apb_psel&&foe_select),.penable(apb_penable),.pwrite(apb_pwrite),\n'
' .pwdata(apb_pwdata),.prdata(foe_prdata),.pready(foe_ready),.pslverror(foe_error));'
)
t = t.replace(
' .pwdata(apb_pwdata),.prdata(math_prdata),.pready(math_ready),.pslverr(math_error));',
' .pwdata(apb_pwdata),.prdata(math_prdata),.pready(math_ready),.pslverr(math_error));\n' + inst)
p.write_text(t, encoding='utf-8')
print('top wired', 'u_foe_pipe' in t)
