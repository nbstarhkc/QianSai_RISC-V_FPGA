@echo off
rem Run a python script with the Efinity environment (PYTHONHOME/PYTHONPATH for
rem the bundled pyserial). Usage: py_efx.cmd <script.py> [args...]
setlocal
call "D:\Efinity\2026.1\bin\setup.bat" >nul 2>&1
"D:\Efinity\2026.1\python311\bin\python.exe" "%~dp0%~1" %2 %3 %4 %5
endlocal
