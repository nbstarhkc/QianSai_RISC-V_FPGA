#!/bin/bash
cd "C:\Users\31212\Desktop\riscv_hdmi\riscv_hdmi"
set EFINITY_HOME=E:\Efinity
export EFINITY_HOME

echo "[1/6] sim tb_sbq"
iverilog -g2012 -Istream/rtl -Irtl -Ivendor/efinix_sim -o stream/build/tb_sbq.exe stream/tb/tb_sbq.sv stream/rtl/blit_queue_w2.v stream/rtl/sprite_batch.v stream/rtl/d2_trig_rom.v vendor/efinix_sim/efx_ram10_lite.v vendor/efinix_sim/efx_dpram10_lite.v 2>/dev/null
vvp stream/build/tb_sbq.exe 2>&1 | grep -E "TB_SBQ"
vvp stream/build/tb_sbq.exe 2>&1 | grep -q "TB_SBQ PASS" || { echo "CHAIN-STOP: sim fail"; exit 1; }

echo "[2/6] synth bit"
cmd //d //c "set EFINITY_HOME=E:\Efinity&& call %EFINITY_HOME%\bin\setup.bat >nul 2>&1&& call stream\scripts\build_fpga_w2.cmd" > stream/build/fpga_chain.log 2>&1
grep -q "pgm :	PASS" stream/build/fpga_chain.log || { echo "CHAIN-STOP: synth fail"; tail -3 stream/build/fpga_chain.log; exit 1; }

echo "[3/6] program bit"
cmd //d //c "set EFINITY_HOME=E:\Efinity&& call %EFINITY_HOME%\bin\setup.bat >nul 2>&1&& python scripts\run_on_board.py" > stream/build/chain_pgm.log 2>&1

echo "[4/6] boot SOA firmware"
cmd //d //c "set EFINITY_HOME=E:\Efinity&& call %EFINITY_HOME%\bin\setup.bat >nul 2>&1&& python scripts\dev.py --no-build --boot --observe 12" > stream/build/chain_boot.log 2>&1

echo "[5/6] rr_bench 15"
cmd //d //c "set EFINITY_HOME=E:\Efinity&& call %EFINITY_HOME%\bin\setup.bat >nul 2>&1&& python scripts\rr_bench.py 15 rr_op9" > stream/build/chain_bench.log 2>&1

echo "[6/6] five games"
cmd //d //c "set EFINITY_HOME=E:\Efinity&& call %EFINITY_HOME%\bin\setup.bat >nul 2>&1&& python scripts\test_all_games_board.py" > stream/build/chain_games.log 2>&1
tail -2 stream/build/chain_games.log
echo "CHAIN-DONE"
