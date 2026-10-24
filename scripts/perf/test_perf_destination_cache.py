"""Isolated destination cache regression; no firmware/SoC/board changes."""
import argparse
import pathlib
import shutil
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--iverilog', default=shutil.which('iverilog') or 'D:/iverilog/bin/iverilog.exe')
    ap.add_argument('--vvp', default=shutil.which('vvp') or 'D:/iverilog/bin/vvp.exe')
    ap.add_argument('--negative', action='store_true', help='also prove dirty-loss and early-done mutants fail')
    args = ap.parse_args()
    source = ROOT / 'stream/rtl/perf_destination_cache_w2.v'
    tb = ROOT / 'stream/tb/tb_perf_destination_cache.sv'
    def run(src, slots, seed, tmp, expect=True, error=0, sector=0, coalesce=0):
        exe = pathlib.Path(tmp) / 'sim.vvp'
        cmd = [args.iverilog, '-g2012', '-I', str(ROOT/'rtl'), '-s', 'tb_perf_destination_cache',
               f'-Ptb_perf_destination_cache.SLOTS={slots}', f'-Ptb_perf_destination_cache.SECTOR_LOAD={sector}', f'-Ptb_perf_destination_cache.COALESCE={coalesce}', '-o', str(exe), str(src), str(tb),
               str(ROOT/'vendor/efinix_sim/efx_ram10_lite.v')]
        cp = subprocess.run(cmd, capture_output=True, text=True)
        if cp.returncode:
            raise RuntimeError(cp.stdout + cp.stderr)
        cp = subprocess.run([args.vvp, str(exe), f'+SEED={seed}'] + ([f'+ERROR={error}'] if error else []), capture_output=True, text=True, timeout=90)
        passed = cp.returncode == 0 and ('PASS destination' in cp.stdout or 'PASS error' in cp.stdout)
        print(cp.stdout.strip())
        if passed != expect:
            raise RuntimeError(f'unexpected result slots={slots} seed={seed}\n{cp.stderr}')
    with tempfile.TemporaryDirectory(prefix='destination_cache_') as tmp:
        for sector in (0, 1):
            for slots in (4, 8):
                for seed in (1, 7, 23, 101, 987):
                    run(source, slots, seed, tmp, sector=sector)
            for error in (1, 2, 3, 4):
                run(source, 8, 1, tmp, error=error, sector=sector)
        for slots in (4, 8):
            for seed in (1, 7, 23, 101, 987):
                run(source, slots, seed, tmp, sector=1, coalesce=1)
        for error in (1, 2, 3, 4):
            run(source, 8, 1, tmp, error=error, sector=1, coalesce=1)
        if args.negative:
            text = source.read_text()
            for name, old, new in (
                ('lost_dirty', 'maskout<=dirty[victim*64+wordno]', 'maskout<=0'),
                ('early_done', 'assign done_valid=state==DONE;', 'assign done_valid=state==DONE||state==WB_B;'),
            ):
                mutant = pathlib.Path(tmp) / (name+'.v')
                assert old in text
                mutant.write_text(text.replace(old, new))
                print('NEGATIVE', name)
                for sector in (0, 1):
                    run(mutant, 8, 1, tmp, expect=False, sector=sector)
                run(mutant, 8, 1, tmp, expect=False, sector=1, coalesce=1)
            mutant = pathlib.Path(tmp) / 'overwrite_valid.v'
            old = '!sectors[victim][row*4+beat+n]&&'
            assert old in text
            mutant.write_text(text.replace(old, "1'b1&&"))
            print('NEGATIVE overwrite_valid_sector')
            run(mutant, 8, 1, tmp, expect=False, sector=1, coalesce=1)
    print('PASS all requested destination cache regressions')

if __name__ == '__main__':
    main()
