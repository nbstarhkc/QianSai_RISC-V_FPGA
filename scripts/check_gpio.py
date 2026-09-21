from pathlib import Path
from jtag_reload import execute

cmd = """halt
echo "GPIO_IN: [read_memory 0xf8015000 32 1]"
resume
shutdown
"""
print(execute(cmd, Path('logs/diag_gpio.log')))
