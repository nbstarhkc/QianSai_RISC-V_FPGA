from pathlib import Path
p=Path(__file__).resolve().parent.parent
s=(p/'outflow/riscv_hdmi.pt.sdc').read_text()
lines=['# Based on Efinity 2026.1 I3 Interface Designer output.']
for line in s.splitlines():
 if 'create_clock' in line and '-name clk_100m ' in line: continue
 if line.startswith('# create_clock') and '-name jtag_inst1_TCK ' in line:
  line=line[2:].replace('<USER_PERIOD>','166.667')
 if line.startswith('create_clock') and '<USER_PERIOD>' in line:
  if 'clk_25m' in line: line=line.replace('<USER_PERIOD>','40.000')
  else: raise RuntimeError(line)
 if not line.strip() or line.startswith('#'): continue
 lines.append(line)
lines += [
 '# Preserve the reference DDR PHY calibration-domain isolation.',
 'set_clock_groups -asynchronous -group {core_clk}',
 'set_clock_groups -asynchronous -group {sdram_clk}',
 'set_clock_groups -asynchronous -group {rx_cal_clk}',
 'set_clock_groups -asynchronous -group {tx_cal_clk}',
 'set_clock_groups -asynchronous -group {jtag_inst1_TCK}',
 'set_clock_groups -asynchronous -group {hdmi_tx_slow_clk hdmi_tx_fast_clk}',
]
(p/'riscv_hdmi.sdc').write_text('\n'.join(lines)+'\n')
