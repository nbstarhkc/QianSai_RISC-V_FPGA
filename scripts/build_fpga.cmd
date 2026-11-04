@echo off
setlocal
set "PATHEXT=.COM;.EXE;.BAT;.CMD;%PATHEXT%"
set "PATH=%SystemRoot%\System32;%SystemRoot%\System32\WindowsPowerShell\v1.0;%PATH%"
cd /d "%~dp0.."
if not defined EFINITY_HOME (
  echo ERROR: EFINITY_HOME is not set.
  exit /b 1
)
call "%EFINITY_HOME%\bin\setup.bat"
python scripts\gen_project_top.py
if errorlevel 1 exit /b 1
python scripts\gen_project_xml.py
if errorlevel 1 exit /b 1
"%EFINITY_HOME%\python311\bin\python.exe" scripts\build_firmware.py --init
if errorlevel 1 exit /b 1
call "%EFINITY_HOME%\bin\efx_run.bat" riscv_hdmi.xml --flow compile
if errorlevel 1 exit /b %errorlevel%
echo FPGA bitstream generated. No JTAG programming was performed.
echo Deploy the generated bitstream and application with scripts\deploy_board.py.
exit /b %errorlevel%
