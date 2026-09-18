"""Read hardware capabilities through JTAG and resume the running CPU."""
import argparse
from pathlib import Path
from jtag_reload import execute

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--out', default='logs/hardware_probe.log')
args = parser.parse_args()
print(execute('echo "CAPABILITIES [read_memory 0xf81000a0 32 3]"\n'
              'echo "PERF [read_memory 0xf8100200 32 4]"\nresume\nshutdown\n',
              Path(args.out)))
