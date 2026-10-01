from jtag_reload import execute
from build_firmware import ROOT
print(execute('echo [reg pc]\necho [read_memory 0xf9007e00 32 4]\necho [read_memory 0xf8100004 32 1]\necho [read_memory 0xf8014004 32 1]\nresume\nshutdown\n',ROOT/'logs/memory_inspect.log'))
