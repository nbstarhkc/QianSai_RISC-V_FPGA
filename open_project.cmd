@echo off
call "D:\Efinity\2026.1\bin\setup.bat"
start "" "%EFINITY_HOME%\bin\efinity.exe" --project "%~dp0riscv_hdmi.xml"
