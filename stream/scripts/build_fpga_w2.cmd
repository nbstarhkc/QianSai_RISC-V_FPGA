@echo off
setlocal
set "PATHEXT=.COM;.EXE;.BAT;.CMD;%PATHEXT%"
set "PATH=%SystemRoot%\System32;%SystemRoot%\System32\WindowsPowerShell\v1.0;%PATH%"
cd /d "%~dp0..\.."
if not defined EFINITY_HOME exit /b 1
call "%EFINITY_HOME%\bin\setup.bat"
python stream\scripts\gen_top_w2.py
if errorlevel 1 exit /b 1
python stream\scripts\gen_xml_w2.py
if errorlevel 1 exit /b 1
"%EFINITY_HOME%\python311\bin\python.exe" scripts\build_firmware.py --init
if errorlevel 1 exit /b 1
call "%EFINITY_HOME%\bin\efx_run.bat" stream\riscv_hdmi_w2.xml --flow compile
if errorlevel 1 exit /b %errorlevel%
echo Stream W2 bitstream generated. No JTAG programming was performed.
echo Run scripts\run_on_board.py then scripts\dev.py --boot for board bring-up.
exit /b 0
