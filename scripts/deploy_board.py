"""Program the FPGA bitstream and load the application into DDR over JTAG."""
import argparse
import os
from pathlib import Path
import re
import subprocess

from build_firmware import APP_BASE
from jtag_reload import ROOT, load_ddr


def program_bitstream(bit, jtag_clock):
    efinity = os.environ.get('EFINITY_HOME')
    if not efinity:
        raise SystemExit('EFINITY_HOME is not set')
    ef = Path(efinity).resolve()
    ef_str = str(ef).replace('\\', '/')
    env = os.environ.copy()
    env['EFINITY_HOME'] = ef_str
    env['PYTHONHOME'] = f'{ef_str}/python311'
    env['PYTHONPATH'] = f'{ef_str}/debugger/bin;{ef_str}/pgm/bin'
    env['PATH'] = (f'{ef_str}/python311/bin;{ef_str}/bin;{ef_str}/pgm/bin;'
                   f'{ef_str}/debugger/bin;' + env.get('PATH', ''))
    env['EFXPGM_HOME'] = f'{ef_str}/pgm'
    env['EFXDBG_HOME'] = f'{ef_str}/debugger'
    env['EFINITY_USER_DIR_INI'] = (
        os.environ.get('LOCALAPPDATA', '').replace('\\', '/') + '/efinity/user_dir.ini')
    programmer = ef / 'pgm/bin/ftdi_pgm.bat'
    listed = subprocess.run(
        ['cmd', '/d', '/c', str(programmer), '--list_usb'],
        capture_output=True, text=True, errors='replace', timeout=90, env=env)
    output = listed.stdout + listed.stderr
    if listed.returncode:
        raise SystemExit(output[-3000:])
    urls = re.findall(r'url\[1\]:\s*(ftdi://0x0403:0x6011:[^\s]+/\d+)', output)
    if len(urls) != 1:
        raise SystemExit('Expected one FT4232H JTAG interface')
    programmed = subprocess.run(
        ['cmd', '/d', '/c', str(programmer), str(bit), '-m', 'jtag',
         '--url', urls[0], '--board_profile', 'Generic Board Profile Using FT4232H',
         '--jtag_clock_freq', str(jtag_clock)],
        capture_output=True, text=True, errors='replace', timeout=300, env=env)
    text = programmed.stdout + programmed.stderr
    if programmed.returncode or 'finished with JTAG programming' not in text:
        raise SystemExit('JTAG programming failed:\n' + text[-3000:])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bit', type=Path, help='bitstream path (defaults to outflow/ or prebuilt/)')
    parser.add_argument('--image', type=Path, help='DDR image path (defaults to the build or prebuilt image)')
    parser.add_argument('--jtag-clock', type=int, choices=(1000000, 3000000, 6000000),
                        default=6000000)
    args = parser.parse_args()
    bit = args.bit
    if bit is None:
        bit = ROOT / 'outflow/riscv_hdmi.bit'
        if not bit.exists():
            bit = ROOT / 'prebuilt/riscv_hdmi.bit'
    image = args.image
    if image is None:
        image = ROOT / 'firmware/build/blit.bin'
        if not image.exists():
            image = ROOT / 'prebuilt/blit.bin'
    bit = bit.resolve()
    image = image.resolve()
    for path, label in ((bit, 'bitstream'), (image, 'application')):
        if not path.is_file() or path.stat().st_size == 0:
            raise SystemExit(f'{label} not found: {path}')
    print(f'Programming FPGA: {bit}', flush=True)
    program_bitstream(bit, args.jtag_clock)
    print(f'Loading DDR image: {image}', flush=True)
    load_ddr(image, APP_BASE, ROOT / 'logs/deploy_ddr.log')
    print('Deployment complete. Start Play.bat to control the board.', flush=True)


if __name__ == '__main__':
    main()
