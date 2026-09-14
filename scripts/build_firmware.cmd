@echo off
setlocal
set "PATHEXT=.COM;.EXE;.BAT;.CMD;%PATHEXT%"
set "PATH=%SystemRoot%\System32;%SystemRoot%\System32\WindowsPowerShell\v1.0;%PATH%"
cd /d "%~dp0.."
if not defined EFINITY_HOME exit /b 1
call "%EFINITY_HOME%\bin\setup.bat"
"%EFINITY_HOME%\python311\bin\python.exe" scripts\build_firmware.py %*
exit /b %errorlevel%
