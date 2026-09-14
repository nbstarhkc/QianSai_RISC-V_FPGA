"""Regenerate riscv_hdmi.sdc from the Interface Designer output in outflow/.

Interface Designer emits the generated clocks with a <USER_PERIOD> placeholder
for user-defined references and hdmi clocks; fill them in from the real values.
With the 1080p60 TMDS PLL the numbers are:
  clk_27m / FB  = 27.000 MHz -> 37.037 ns   (PLL reference and feedback clock)
  hdmi_tx_slow_clk = 148.500 MHz -> 6.734 ns   (pixel clock)
  hdmi_tx_fast_clk = 742.500 MHz -> 1.347 ns   (5x serial clock)
"""
from pathlib import Path

PERIODS = {
    'clk_25m': '40.000',
    'clk_27m': '37.037',
    'FB': '37.037',
    'hdmi_tx_slow_clk': '6.734',
    'hdmi_tx_fast_clk': '1.347',
}

p = Path(__file__).resolve().parent.parent
s = (p / 'outflow/riscv_hdmi.pt.sdc').read_text()
lines = ['# Based on Efinity 2026.1 I3 Interface Designer output.']
for line in s.splitlines():
    if 'create_clock' in line and '-name clk_100m ' in line:
        continue
    if line.startswith('# create_clock') and '-name jtag_inst1_TCK ' in line:
        line = line[2:].replace('<USER_PERIOD>', '166.667')
    if line.startswith('create_clock') and '<USER_PERIOD>' in line:
        name = None
        for cand in PERIODS:
            if '{%s}' % cand in line or '-name %s ' % cand in line:
                name = cand
                break
        if name is None:
            raise RuntimeError(line)
        line = line.replace('<USER_PERIOD>', PERIODS[name])
    if not line.strip() or line.startswith('#'):
        continue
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
(p / 'riscv_hdmi.sdc').write_text('\n'.join(lines) + '\n')
print('riscv_hdmi.sdc written')
