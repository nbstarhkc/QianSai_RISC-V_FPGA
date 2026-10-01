@echo off
if not defined EFINITY_HOME (
  echo ERROR: EFINITY_HOME is not set. Example: set EFINITY_HOME=E:\Efinity
  exit /b 1
)
call "%EFINITY_HOME%\bin\setup.bat"
start "" "%EFINITY_HOME%\bin\efinity.exe" --project "%~dp0..\riscv_hdmi.xml"
