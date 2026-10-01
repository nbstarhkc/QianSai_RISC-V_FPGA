"""Diag v2: distinguish 'CPU held in reset' from 'trap storm at mtvec=0'.

resume 300ms then re-read PC: moving PC = core is out of reset and looping on
faults (OCR content in the live bitstream is bad); frozen PC = reset held.
Also reads the live OCR head, boot mailbox, DDR app head and, best-effort,
mtvec/mcause/mepc CSRs.
"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute, ROOT

script = '''
halt
set pcv [lindex [get_reg pc] 1]
echo "PC1=$pcv"
echo "OCR_HEAD=[read_memory 0xf9000000 32 4]"
echo "MAILBOX=[read_memory 0xf9007e00 32 3]"
if {[catch {echo "DDR_APP=[read_memory 0x00800000 32 4]"} e]} { echo "DDR_ERR=$e" }
resume
after 300
halt
set pcv2 [lindex [get_reg pc] 1]
echo "PC2=$pcv2"
catch { echo "MTVEC=[lindex [get_reg mtvec] 1]" } e1
catch { echo "MCAUSE=[lindex [get_reg mcause] 1]" } e2
catch { echo "MEPC=[lindex [get_reg mepc] 1]" } e3
shutdown
'''
log = ROOT / 'logs' / 'diag_bootpc2.log'
try:
    print(execute(script, log))
except RuntimeError as exc:
    print('=== execute failed, log follows ===')
    print(Path(log).read_text(encoding='utf-8', errors='replace'))
