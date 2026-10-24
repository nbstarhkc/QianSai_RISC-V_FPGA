#!/usr/bin/env python3
"""Standalone Icarus tile regression; no firmware, board, or PnR operations."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
TOOLS = Path(os.environ.get("IVERILOG_BIN", "D:/iverilog/bin"))


def run(args):
    return subprocess.run([str(x) for x in args], cwd=ROOT, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          timeout=90)


def main():
    for mode in (0, 1):
        print(f"MGMT_BURST={mode}")
        for pipe in (0, 1):
            print(f"LOCAL_PIPE={pipe}")
            for management in ((0, 1) if pipe else (0,)):
                print(f"MGMT_PIPE={management}")
                test_mode(mode, pipe, management)

    for mode in (0, 1):
        for pipe in (0, 1):
            for management in ((0, 1) if pipe else (0,)):
                print(f"TILE_W=32 MGMT_BURST={mode} LOCAL_PIPE={pipe} MGMT_PIPE={management}")
                test_mode(mode, pipe, management, 32)


def test_mode(mode, pipe, management, width=16):
    with tempfile.TemporaryDirectory(prefix="perf_tile_") as tmp:
        image = Path(tmp) / "tile.vvp"
        compile_result = run([TOOLS / "iverilog.exe", "-g2012", "-DPERF_TILE_MON", "-s",
                              "tb_perf_tile_target_w2", f"-Ptb_perf_tile_target_w2.MGMT_BURST={mode}",
                              f"-Ptb_perf_tile_target_w2.LOCAL_PIPE={pipe}",
                              f"-Ptb_perf_tile_target_w2.MGMT_PIPE={management}",
                              f"-Ptb_perf_tile_target_w2.TILE_W={width}", "-I", ROOT / "stream/rtl",
                              "-o", image, ROOT / "stream/tb/tb_perf_tile_target_w2.sv",
                              ROOT / "stream/rtl/perf_tile_target_w2.v",
                              ROOT / "vendor/efinix_sim/efx_ram10_lite.v"])
        if compile_result.returncode:
            raise SystemExit(compile_result.stdout)
        for seed in (1, 7, 42, 137, 2026):
            result = run([TOOLS / "vvp.exe", image, f"+SEED={seed}"])
            print(result.stdout, end="")
            if result.returncode or "PASS" not in result.stdout:
                raise SystemExit("tile positive regression failed")
        result = run([TOOLS / "vvp.exe", image, "+SEED=1", "+FAST_DDR"])
        print("FAST_DDR deterministic latency probe")
        print(result.stdout, end="")
        if result.returncode or "PASS" not in result.stdout:
            raise SystemExit("fast DDR management cadence failed")
        result = run([TOOLS / "vvp.exe", image, "+SEED=7", "+NEGATIVE"])
        if result.returncode == 0 or "framebuffer mismatch" not in result.stdout:
            raise SystemExit("negative control failed to detect oracle corruption\n" + result.stdout)
        print("PASS negative control: framebuffer mismatch detected")
        print("PASS all tile regressions (5 randomized seeds + negative control)")


if __name__ == "__main__":
    main()
