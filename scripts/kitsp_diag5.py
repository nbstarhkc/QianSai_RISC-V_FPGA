"""kit op9 板上取证 5：实际失败的环槽内容（slot24）+ burst_cap。"""
import re
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute

script = '''
for {set i 0} {$i < 20} {incr i} {
 set w [lindex [read_memory [expr {0x00cbe000 + $i*4}] 32 1] 0]
 echo [format "SL24 %02d %08x" $i $w]
}
for {set i 0} {$i < 20} {incr i} {
 set w [lindex [read_memory [expr {0x00cbb000 + $i*4}] 32 1] 0]
 echo [format "SL21 %02d %08x" $i $w]
}
foreach a {0xf9004324 0x02a6a504 0x02034354 0x02034358 0x0203435c} {
 set v [lindex [read_memory $a 32 1] 0]
 echo "MEM $a [format %08x $v]"
}
resume
'''
log = execute(script, 'logs/kitsp_diag5.log')
for line in log.splitlines():
    if re.search(r'SL2|MEM ', line):
        print(line)
