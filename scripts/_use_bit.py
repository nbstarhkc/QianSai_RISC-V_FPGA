"""用 JTAG 配置指定 bit（不写 Flash）。Efinity python + setup.bat 环境。

用法：python scripts/_use_bit.py outflow/exp_latency.bit
"""
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
bit = Path(sys.argv[1])
if not bit.exists():
    raise SystemExit('bit not found: %s' % bit)
ef = Path(os.environ['EFINITY_HOME'])
ef_python = ef / 'python311/bin/python.exe'
guard = ROOT / 'scripts' / 'flash_programmer_guard.py'
env = os.environ.copy()
ef_str = str(ef).replace('\\', '/')
env['PATH'] = f'{ef_str}/python311/bin;{ef_str}/bin;{ef_str}/pgm/bin;{ef_str}/debugger/bin;' + env.get('PATH', '')
env['PYTHONHOME'] = f'{ef_str}/python311'
env['PYTHONPATH'] = f'{ef_str}/debugger/bin;{ef_str}/pgm/bin'
env['EFINITY_HOME'] = ef_str
env['EFXPGM_HOME'] = f'{ef_str}/pgm'
env['EFXDBG_HOME'] = f'{ef_str}/debugger'


def run(params):
    r = subprocess.run([str(ef_python), str(guard), *map(str, params)],
                       cwd=ROOT, env=env, capture_output=True, text=True,
                       errors='replace', timeout=600)
    return r.stdout + r.stderr


targets = run(['--list_usb'])
urls = re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)', targets)
if len(urls) != 1:
    raise SystemExit('Expected one FT4232H JTAG interface, got %r' % urls)
common = ['--url', urls[0], '--board_profile',
          'Generic Board Profile Using FT4232H', '--jtag_clock_freq', '6000000']
text = run([str(bit), '-m', 'jtag', *common])
print(text[-600:], flush=True)
if 'rror' in text and '0 error' not in text.lower():
    raise SystemExit('bit configuration reported errors')
print('[use_bit] configured', bit, flush=True)
