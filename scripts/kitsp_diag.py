"""kit op9 板上取证：halt 后 dump 命令环槽位 + 队列状态（fail() 现场）。"""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from jtag_reload import execute

words = []
for s in range(3):
    words.append('''
for {set i 0} {$i < 20} {incr i} {
 set w [lindex [read_memory [expr {$rb + %d*4096 + $i*4}] 32 1] 0]
 echo [format "SLOT%d W%%02d=%%08x" %d $i $w]
}
''' % (s, s, s))

script = '''
set st [lindex [read_memory 0xf8100058 32 1] 0]
echo "QSTAT=[format %08x $st]"
set fe [lindex [read_memory 0xf8100068 32 1] 0]
echo "FERR=[format %08x $fe]"
set rb [lindex [read_memory 0xf81000b0 32 1] 0]
set ft [lindex [read_memory 0xf81000b4 32 1] 0]
set fg [lindex [read_memory 0xf81000b8 32 1] 0]
echo "FBASE=[format %08x $rb] FTAIL=[format %08x $ft] FGOT=[format %08x $fg]"
''' + ''.join(words) + '''
set sb [lindex [read_memory 0xf8100908 32 1] 0]
echo "SBSTAT=[format %08x $sb]"
resume
'''
log = execute(script, 'logs/kitsp_diag1.log')
print(log[-3000:])
