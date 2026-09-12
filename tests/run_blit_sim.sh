#!/usr/bin/env bash
# Compile and run the blit_dma unit test under ModelSim.
#   usage: tests/run_blit_sim.sh [logname]
# Rebuilds work_blit from scratch so a stale library can never mask an RTL edit.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MS="/d/modelsim_new/win64"
LOG="${1:-blit_dma.log}"
DEFS="${2:-}"   # optional extra vlog defines, e.g. +define+RING2

cd "$ROOT/tests"
rm -rf work_blit
"$MS/vlib.exe" work_blit >/dev/null
"$MS/vlog.exe" -sv $DEFS -work work_blit ../rtl/pixel_operator.v ../rtl/blit_dma.v tb_blit_dma.sv 2>&1 | grep -E "Error|error|Warning: .*blit" || true
"$MS/vsim.exe" -c -onfinish exit -work work_blit tb_blit_dma -do "run -all; quit -f" -l "$LOG" 2>&1 | grep -vE "^# //|^# Loading|^# Start|^# \*\* Note" | tail -20
echo "--- log: tests/$LOG"
grep -c FAIL "$LOG" 2>/dev/null | sed 's/^/FAIL lines: /' || echo "FAIL lines: 0"
