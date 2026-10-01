"""JTAG-program outflow/riscv_hdmi.bit into FPGA SRAM (volatile, no Flash write).

flash_image.py 的环境注入原样复用；本机 VCP 与 JTAG 不能并行（见 HANDOFF），
所以这里全程不打开串口。烧完由 OpenOCD 诊断脚本读计数器验证。
"""
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ef = Path(os.environ['EFINITY_HOME'])
pgm_bat = ef / 'pgm/bin/ftdi_pgm.bat'
bit = ROOT / 'outflow/riscv_hdmi.bit'

env = os.environ.copy()
ef_str = str(ef).replace('\\', '/')
env['PATH'] = f'{ef_str}/python311/bin;{ef_str}/bin;{ef_str}/pgm/bin;{ef_str}/debugger/bin;' + env.get('PATH', '')
env['PYTHONHOME'] = f'{ef_str}/python311'
env['PYTHONPATH'] = f'{ef_str}/debugger/bin;{ef_str}/pgm/bin'
env['EFINITY_HOME'] = ef_str
env['EFXPGM_HOME'] = f'{ef_str}/pgm'
env['EFXDBG_HOME'] = f'{ef_str}/debugger'
env['EFINITY_USER_DIR_INI'] = os.environ.get('LOCALAPPDATA', '').replace('\\', '/') + '/efinity/user_dir.ini'

ef_python = ef / 'python311/bin/python.exe'
logdir = ROOT / 'logs' / time.strftime('jtagcfg_%Y%m%d_%H%M%S')
logdir.mkdir(parents=True)


def run(params, name, required=None):
    launcher = [str(ef_python), str(ROOT / 'scripts/flash_programmer_guard.py'), *map(str, params)]
    r = subprocess.run(launcher, cwd=ROOT, env=env, capture_output=True, text=True,
                       errors='replace', timeout=180)
    text = r.stdout + r.stderr
    (logdir / name).write_text(text, encoding='utf-8')
    if r.returncode or (required and required not in text):
        raise RuntimeError(f'{name} failed:\n' + text[-3000:])
    return text


targets = run(['--list_usb'], 'usb.log')
urls = re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/2)', targets)
if len(urls) != 1:
    raise RuntimeError('Expected one FT4232H JTAG interface, got: ' + targets[-500:])
out = run([bit, '-m', 'jtag', '--url', urls[0],
           '--board_profile', 'Generic Board Profile Using FT4232H',
           '--jtag_clock_freq', '6000000'], 'jtag.log', required='finished with JTAG programming')
print('JTAG SRAM configured:', bit)
print('logdir:', logdir)
