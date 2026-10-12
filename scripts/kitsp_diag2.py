"""kit op9 板上取证 2：CPU 侧环簿记 + 环槽实际内容。"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute

slot_words = []
for s in range(2):
    slot_words.append('''
for {set i 0} {$i < 20} {incr i} {
 set w [lindex [read_memory [expr {$rb + %d*4096 + $i*4}] 32 1] 0]
 echo [format "SLOT%d W%%02d=%%08x" %d $i $w]
}
''' % (s, s, s))

script = '''
foreach a {0xf9004388 0xf900438c 0xf9004390 0xf9004394 0xf9004398 0xf900439c 0xf90043a0 0x02034354 0x02034358 0x0203435c} {
 set v [lindex [read_memory $a 32 1] 0]
 echo "MEM $a=[format %08x $v]"
}
set rb [lindex [read_memory 0xf81000b0 32 1] 0]
echo "FBASE=[format %08x $rb]"
''' + ''.join(slot_words) + '''
resume
'''
log = execute(script, 'logs/kitsp_diag2.log')
import re
for line in log.splitlines():
    if re.search(r'MEM |SLOT|FBASE', line):
        print(line)
