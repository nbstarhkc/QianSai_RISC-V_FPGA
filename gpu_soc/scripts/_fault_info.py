#!/usr/bin/env python3
"""Show the trap mailbox: status, mcause, mepc, mtval (0xf9007e00..0f)."""
from pathlib import Path
from jtag_reload import execute

print(execute('echo "MAIL [read_memory 0xf9007e00 32 4]"\n'
              'echo "VIDEO [read_memory 0xf8100110 32 2]"\n'
              'resume\nshutdown\n',
              Path('logs/fault_info.log')))
