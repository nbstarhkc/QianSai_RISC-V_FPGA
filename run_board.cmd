@echo off
rem Wrapper so the Efinity environment is loaded before run_on_board.py.
rem Usage: run_board.cmd [seconds]
setlocal
call "D:\Efinity\2026.1\bin\setup.bat" >nul 2>&1
set SECS=%1
if "%SECS%"=="" set SECS=12
"D:\Efinity\2026.1\python311\bin\python.exe" "%~dp0run_on_board.py" --seconds %SECS%
endlocal
