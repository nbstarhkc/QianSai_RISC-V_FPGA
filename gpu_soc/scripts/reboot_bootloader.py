"""Re-enter the OCR bootloader so it stages the Flash image into DDR itself."""
from pathlib import Path

from jtag_reload import execute

cmd = '''
halt
echo "MAIL_BEFORE: [read_memory 0xf9007e00 32 4]"
echo "APP_BEFORE: [read_memory 0x00800000 32 4]"
resume 0xf9000000
sleep 3000
halt
echo "PC: [reg pc]"
echo "MAIL_AFTER: [read_memory 0xf9007e00 32 4]"
echo "APP_AFTER: [read_memory 0x00800000 32 4]"
echo "DICT_AFTER: [read_memory 0x00c76be8 32 4]"
echo "TAIL_AFTER: [read_memory 0x00c20000 32 4]"
resume
shutdown
'''
print(execute(cmd, Path('logs/reboot_bootloader.log'), timeout=120))
