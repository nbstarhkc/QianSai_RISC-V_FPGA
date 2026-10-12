"""kit op9 板上取证 4：halt 时 CPU PC/寄存器现场。"""
import re
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute

script = '''
reg
echo "PCSPLIT"
set i 0
foreach a {0xf9004380 0xf9004384 0xf9004388 0xf900438c 0xf9004390 0xf9004394 0xf9004398 0xf900439c 0xf90043a0 0xf90043b4} {
 set v [lindex [read_memory $a 32 1] 0]
 echo "MEM $a [format %08x $v]"
}
resume
'''
log = execute(script, 'logs/kitsp_diag4.log')
print(log[-2500:])
