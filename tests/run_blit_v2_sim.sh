#!/usr/bin/env bash
# Compile and run the blit_dma_v2 unit test under ModelSim.
#   usage: tests/run_blit_v2_sim.sh [logname]
# Rebuilds work_blit2 from scratch so a stale library can never mask an RTL edit.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MS="/d/modelsim_new/win64"
LOG="${1:-blit2_v2.log}"
DEFS="${2:-}"   # optional extra vlog defines

cd "$ROOT/tests"
rm -rf work_blit2
"$MS/vlib.exe" work_blit2 >/dev/null
"$MS/vlog.exe" -sv $DEFS -work work_blit2 ../rtl/pixel_operator_v2.v ../rtl/blit_dma_v2.v tb_blit_dma_v2.sv 2>&1 | grep -E "Error|error" || true
"$MS/vsim.exe" -c -onfinish exit -work work_blit2 tb_blit_dma_v2 -do "run -all; quit -f" -l "$LOG" 2>&1 | grep -vE "^# //|^# Loading|^# Start" | tail -30
echo "--- log: tests/$LOG"
