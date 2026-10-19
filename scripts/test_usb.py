"""Run the FPGA USB gamepad RTL testbenches (Icarus Verilog).

The design and tests come from the ``feature/usb-gamepad`` branch. That branch
ran them under ModelSim; the same SystemVerilog compiles and passes under the
Icarus Verilog gate the rest of this worktree already uses (scripts/test_rtl.py).
"""
import os
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parent.parent

RTL = [
    'rtl/apb_usb_cdc.v', 'rtl/usb_gamepad_host.v', 'rtl/usb_gamepad_auto.v',
    'rtl/usb_host_reg_io.v', 'rtl/usb_gamepad_snapshot.v', 'rtl/usb_gamepad_outbox.v',
    'vendor/core_usb_host/src_v/usbh_host.v',
    'vendor/core_usb_host/src_v/usbh_sie.v',
    'vendor/core_usb_host/src_v/usbh_fifo.v',
    'vendor/core_usb_host/src_v/usbh_crc16.v',
    'vendor/core_usb_host/src_v/usbh_crc5.v',
    'vendor/core_usb_fs_phy/src_v/usb_fs_phy.v',
]
TB_MAIN = ['tests/tb_apb_usb_cdc.sv', 'tests/tb_usb_gamepad_host.sv',
           'tests/tb_usb_gamepad_auto.sv']
TB_IO = ['tests/tb_usb_gamepad_io.sv', 'tests/tb_usb_autonomous_host.sv']
TESTS = [('tb_apb_usb_cdc', 'tests/tb_apb_usb_cdc.sv'),
         ('tb_usb_gamepad_host', 'tests/tb_usb_gamepad_host.sv'),
         ('tb_usb_gamepad_auto', 'tests/tb_usb_gamepad_auto.sv'),
         ('tb_usb_gamepad_io', 'tests/tb_usb_gamepad_io.sv'),
         ('tb_usb_autonomous_host', 'tests/tb_usb_autonomous_host.sv')]


def main():
    compiler = os.environ.get('IVERILOG') or shutil.which('iverilog')
    runtime = os.environ.get('VVP') or shutil.which('vvp')
    if not compiler and Path('/mnt/c/iverilog/bin/iverilog.exe').exists():
        compiler, runtime = '/mnt/c/iverilog/bin/iverilog.exe', '/mnt/c/iverilog/bin/vvp.exe'
    if not compiler or not runtime:
        raise SystemExit('Set IVERILOG and VVP, or install Icarus Verilog')
    out = ROOT / 'logs/usb_rtl'
    out.mkdir(parents=True, exist_ok=True)
    failures = []
    for name, tb in TESTS:
        binary = out / (name + '.vvp')
        compile_result = subprocess.run(
            [compiler, '-g2012', '-s', name, '-o', str(binary), *RTL, tb],
            cwd=ROOT, capture_output=True, text=True, errors='replace')
        if compile_result.returncode:
            failures.append(name + ' (compile)')
            print(compile_result.stdout[-2000:] + compile_result.stderr[-2000:])
            continue
        run_result = subprocess.run([runtime, str(binary)], cwd=ROOT,
                                    capture_output=True, text=True, errors='replace',
                                    timeout=600)
        text = run_result.stdout + run_result.stderr
        (out / (name + '.log')).write_text(text, encoding='utf-8')
        if run_result.returncode or not re.search(r'^PASS:', text, re.M):
            failures.append(name)
            print(text[-2000:])
        else:
            print(name + ': PASS', flush=True)
    if failures:
        raise SystemExit('USB RTL failures: ' + ', '.join(failures))
    print('USB RTL testbenches PASS', flush=True)


if __name__ == '__main__':
    main()
