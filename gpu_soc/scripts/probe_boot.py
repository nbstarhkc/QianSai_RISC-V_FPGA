"""Run the OCR loader on an already configured board and capture its read-only Flash probe."""
import time
import serial
from jtag_reload import execute
from build_firmware import BUILD, ROOT
with serial.Serial('COM22',230400,timeout=.2) as port:
    execute('load_image {%s} 0xf9000000 bin\nresume 0xf9000000\nshutdown\n' % (BUILD/'boot.bin').as_posix(), ROOT/'logs/boot_probe_jtag.log')
    deadline=time.monotonic()+6;data=bytearray()
    while time.monotonic()<deadline:data.extend(port.read(2048))
text=data.decode('ascii',errors='replace');print(text)
(ROOT/'logs/boot_probe_uart.log').write_text(text,encoding='utf-8')
