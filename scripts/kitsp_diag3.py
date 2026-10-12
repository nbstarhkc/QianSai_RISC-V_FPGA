"""kit op9 板上取证 3：staging 快照（失败子描述符）+ g_sp_kit 残留确认。"""
import re
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute

script = '''
for {set i 0} {$i < 20} {incr i} {
 set a [expr {0xf810000c + $i*4}]
 set w [lindex [read_memory $a 32 1] 0]
 echo [format "STG %02d %08x" $i $w]
}
foreach a {0xf9004388 0xf900438c 0xf9004390 0xf9004394 0xf9004398 0x02034354 0x02034358 0x0203435c} {
 set v [lindex [read_memory $a 32 1] 0]
 echo "MEM $a [format %08x $v]"
}
set g [lindex [read_memory 0x02a6a504 32 1] 0]
echo "PROBE [format %08x $g]"
resume
'''
log = execute(script, 'logs/kitsp_diag3.log')
for line in log.splitlines():
    if re.search(r'STG |MEM |PROBE', line):
        print(line)
