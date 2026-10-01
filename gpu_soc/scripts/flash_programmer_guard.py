"""Run Efinity with a checked no-op for unchanged EF6017 status writes.

The installed W25Q status-write path can time out waiting for WEL to clear
even when SR1/SR2 are already zero. Avoid redundant nonvolatile status writes;
never skip a requested protection change, erase, program, or verification.
Vendor installation files are not changed.
"""
import os
from pathlib import Path
import runpy
import sys


def skip_unchanged_status(flash, requested):
    before = flash._read_status(False)
    if before & 1 or (before & 0xfc) != (requested & 0xfc):
        return False
    status2 = flash._read_status2(False)
    flash._disable_write(sync=True)
    after = flash._read_status(False)
    if after != (before & 0xfc) or flash._read_status2(False) != status2:
        raise RuntimeError('Flash status changed or WEL did not clear during checked no-op')
    print(f'Unchanged Flash status verified: SR1={after:02x} SR2={status2:02x}; '
          'nonvolatile status write skipped.', flush=True)
    return True


def main():
    ef = Path(os.environ['EFINITY_HOME'])
    sys.path[:0] = [str(ef/'debugger/bin'), str(ef/'pgm/bin'), str(ef/'python311/Lib/site-packages')]
    ef_str = str(ef).replace('\\', '/')
    os.environ['EFINITY_HOME'] = ef_str
    os.environ['EFXPGM_HOME'] = f'{ef_str}/pgm'
    os.environ['EFXDBG_HOME'] = f'{ef_str}/debugger'
    os.environ['EFINITY_USER_DIR_INI'] = os.environ.get('LOCALAPPDATA', '').replace('\\', '/') + '/efinity/user_dir.ini'
    from efx_pgm.jtag2SpiEfinixFlash import W25QFlashDeviceExt
    original_init = W25QFlashDeviceExt.__init__
    original_status = W25QFlashDeviceExt._write_status
    original_unlock = W25QFlashDeviceExt.unlock

    def initialize(self, driver, jedec):
        original_init(self, driver, jedec)
        self._project_status_guard = bytes(jedec) == bytes.fromhex('ef6017')

    def write_status(self, val, sync):
        if self._project_status_guard and skip_unchanged_status(self, val):
            return
        return original_status(self, val, sync)

    def unlock(self, sync):
        if self._project_status_guard and skip_unchanged_status(self, 0):
            return
        return original_unlock(self, sync)

    W25QFlashDeviceExt.__init__ = initialize
    W25QFlashDeviceExt._write_status = write_status
    W25QFlashDeviceExt.unlock = unlock
    sys.argv[0] = str(ef/'pgm/bin/efx_pgm/ftdi_program.py')
    runpy.run_path(sys.argv[0], run_name='__main__')


if __name__ == '__main__':
    main()
