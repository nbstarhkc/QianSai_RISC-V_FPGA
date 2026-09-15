@echo off
rem Compile the v2 engine design into a bitstream (synthesis + PnR + bitgen).
rem Run from the project root: compile_bit.cmd [xml]
rem NOTE: this calls efx_run directly and deliberately does NOT run build_boot.ps1,
rem so the bootloader RAM init .bin files (and therefore the on-chip loader) stay
rem exactly as they are - only the RTL changes flow into the bitstream.
setlocal
set XML=%1
if "%XML%"=="" set XML=riscv_hdmi.xml
cd /d "%~dp0"
call "D:\Efinity\2026.1\bin\setup.bat" >nul 2>&1
call "D:\Efinity\2026.1\bin\efx_run.bat" %XML% --flow compile
endlocal
