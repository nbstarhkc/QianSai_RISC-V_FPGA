"""P1-e quantitative acceptance readback (cold boot already user-confirmed).

Reads via OpenOCD while the smoke app runs:
  PC                     -> expect inside DDR app region (0x00800000..)
  MAILBOX 0xf9007e00     -> expect 0 (no stop()/trap this boot)
  scanout front 0xf8100110 -> expect FB0 0x00100000 after present
  frames 0xf8100114 (gray), underflow 0xf8100118 (gray), errors 0xf810011c
  framebuffer 0x00100000 -> expect 0xFF2060A0 fill
"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
set pcv [lindex [get_reg pc] 1]
echo "PC=$pcv"
echo "MAILBOX=[read_memory 0xf9007e00 32 3]"
echo "FRONT=[read_memory 0xf8100110 32 1]"
echo "FRAMES=[read_memory 0xf8100114 32 1]"
echo "UF=[read_memory 0xf8100118 32 1]"
echo "AXIERR=[read_memory 0xf810011c 32 1]"
if {[catch {echo "FB0WORD=[read_memory 0x00100000 32 4]"} e]} { echo "FB_ERR=$e" }
resume
shutdown
'''
log = ROOT / 'logs' / 'diag_p1_accept.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed, log follows ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
