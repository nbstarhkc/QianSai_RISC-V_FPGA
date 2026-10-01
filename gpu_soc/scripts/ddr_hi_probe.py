"""Probe DDR above the 5 MiB application window (JTAG halt, write/read, resume).

The game center keeps CPU-only working state in a high DDR region so it does not
crowd the 0x0080_0000..0x00d0_0000 window the affine engine can read. That only
works if those addresses are backed by real DDR3, which this proves on the board.
"""
from pathlib import Path
from jtag_reload import execute

cmd = r"""halt
write_memory 0x02000000 32 {0xa5a5a5a5}
write_memory 0x03000000 32 {0x5a5a5a5a}
write_memory 0x04000000 32 {0x12345678}
echo "HI 0x02000000: [read_memory 0x02000000 32 1]"
echo "HI 0x03000000: [read_memory 0x03000000 32 1]"
echo "HI 0x04000000: [read_memory 0x04000000 32 1]"
resume
shutdown
"""
print(execute(cmd, Path('logs/ddr_hi_probe.log')))
