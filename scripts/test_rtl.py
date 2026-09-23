"""Run reproducible Icarus gates; retain commands, output and exit codes."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
SOURCES = [f"rtl/{name}.v" for name in (
    "axi_render_target", "blit_dma", "blit_queue", "axi_bridge_128", "axi_read_mux",
    "pixel_operator", "sprite_cache", "sprite_tint", "video_scanout", "perf_monitor",
    "math_accel", "efx_bram_tdp", "efx_bram_sdp")]
# Simulation-only models of the hard EFX_DPRAM10 / EFX_RAM10 blocks the
# generated IP wraps. Default to the lightweight behavioural equivalents so the
# regression stays fast; set RTL_HARD_BRAM_MODEL=1 to run against Efinix's
# bit-accurate models (same ports, ~10x slower). Neither file is in the Efinity
# project list, so synthesis always maps the device primitive.
if os.environ.get("RTL_HARD_BRAM_MODEL"):
    SOURCES += ["vendor/efinix_sim/efx_dpram10.v", "E:/Efinity/sim_models/verilog/efx_ram10.v"]
else:
    SOURCES += ["vendor/efinix_sim/efx_dpram10_lite.v", "vendor/efinix_sim/efx_ram10_lite.v"]
GATES = ["tb_mux", "tb_mux2", "tb_bridge", "tb_bridge2", "tb_bridge_read", "tb_bridge_stream",
         "tb_bridge_wr", "tb_blit", "tb_blit2", "tb_queue", "tb_affine", "tb_fetch"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tests", nargs="*", help="test[:PARAM=value,...]")
    parser.add_argument("--out", default="logs/rtl_regression")
    parser.add_argument("--rtl-dir", default="rtl")
    parser.add_argument("--timeout", type=float, default=900,
                        help="wall-clock seconds allowed per compile/simulation")
    args = parser.parse_args()
    compiler = os.environ.get("IVERILOG") or shutil.which("iverilog")
    runtime = os.environ.get("VVP") or shutil.which("vvp")
    if not compiler and Path("/mnt/c/iverilog/bin/iverilog.exe").exists():
        compiler, runtime = "/mnt/c/iverilog/bin/iverilog.exe", "/mnt/c/iverilog/bin/vvp.exe"
    if not compiler or not runtime:
        parser.error("Set IVERILOG and VVP, or install Icarus Verilog")
    out = Path(args.out)
    (ROOT / out).mkdir(parents=True, exist_ok=True)
    results = []
    tests = args.tests or GATES + ["tb_perf_apb", "tb_mux_protocol", "tb_math_accel", "tb_target_pipeline",
                                  "tb_affine_bridge:PIPE_BG=1,READ_LATENCY=80", "tb_integration"]
    for spec in tests:
        name, _, params = spec.partition(":")
        label = spec.replace(":", "_").replace(",", "_").replace("=", "-")
        binary = (out / (label + ".vvp")).as_posix()
        options = [f"-P{name}.{p}" for p in params.split(",") if p]
        commands = [[compiler, "-g2012", "-s", name, *options, "-o", binary,
                     f"tests/{name}.sv", *[s.replace('rtl/', args.rtl_dir + '/', 1) for s in SOURCES]], [runtime, binary]]
        output = []
        code = 0
        for command in commands:
            output.append(json.dumps(command) + "\n")
            try:
                proc = subprocess.run(command, cwd=ROOT, capture_output=True,
                                      text=True, errors="replace", timeout=args.timeout)
                output.append(proc.stdout + proc.stderr)
                code = proc.returncode
                if not code and re.search(r"FATAL|FAIL|TIMEOUT|MISMATCH", proc.stdout + proc.stderr):
                    code = 1
            except subprocess.TimeoutExpired as exc:
                for partial in (exc.stdout, exc.stderr):
                    if partial:
                        output.append(partial.decode(errors="replace") if isinstance(partial, bytes) else partial)
                output.append("TIMEOUT\n" + str(exc))
                code = 124
            if code:
                break
        (ROOT / out / (label + ".log")).write_text("".join(output), encoding="utf-8")
        results.append({"test": spec, "exit_code": code})
        print(f"{spec}: {'PASS' if code == 0 else 'FAIL'} ({code})", flush=True)
    (ROOT / out / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    return int(any(item["exit_code"] for item in results))


if __name__ == "__main__":
    sys.exit(main())
