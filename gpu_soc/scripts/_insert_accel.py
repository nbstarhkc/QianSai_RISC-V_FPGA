from pathlib import Path

p = Path('rtl/ddr3_example_top.v')
s = p.read_text()
needle = '.paddr(apb_paddr[7:0]),.psel(apb_psel&&perf_select),.penable(apb_penable),.pwrite(apb_pwrite),'
assert s.count(needle) == 1, s.count(needle)
lines = s.splitlines(True)
at = next(i for i, line in enumerate(lines) if '.paddr(apb_paddr[7:0]),.psel(apb_psel&&perf_select)' in line)
instance = '''math_accel u_math_accel(
 .clk(user_clk),.reset(soc_reset),
 .paddr(apb_paddr[7:0]),.psel(apb_psel&&math_select),.penable(apb_penable),.pwrite(apb_pwrite),
 .pwdata(apb_pwdata),.prdata(math_prdata),.pready(math_ready),.pslverr(math_error));
'''
lines[at+2:at+2] = [instance]
p.write_text(''.join(lines))

p = Path('riscv_hdmi.xml')
s = p.read_text()
needle = '        <efx:design_file name="rtl/ddr3_example_top.v" version="default" library="default" />\n'
assert s.count(needle) == 1, s.count(needle)
p.write_text(s.replace(needle, needle + '        <efx:design_file name="rtl/math_accel.v" version="default" library="default" />\n'))
