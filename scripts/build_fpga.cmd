@echo off
setlocal
set "PATHEXT=.COM;.EXE;.BAT;.CMD;%PATHEXT%"
set "PATH=%SystemRoot%\System32;%SystemRoot%\System32\WindowsPowerShell\v1.0;%PATH%"
cd /d "%~dp0.."
if not defined EFINITY_HOME exit /b 1
call "%EFINITY_HOME%\bin\setup.bat"
"%EFINITY_HOME%\python311\bin\python.exe" scripts\build_firmware.py --init
if errorlevel 1 exit /b 1
call "%EFINITY_HOME%\bin\efx_run.bat" riscv_hdmi.xml --flow compile
if errorlevel 1 exit /b %errorlevel%
echo Bitstream generated. No JTAG programming was performed.
echo Run scripts\run_on_board.py separately to configure the FPGA SRAM.
exit /b 0
