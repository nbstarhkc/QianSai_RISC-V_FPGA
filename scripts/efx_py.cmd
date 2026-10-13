@echo off
rem Run a Python script with the environment bin/setup.bat exports.  The IPM
rem server dlopens libdevicedb_wrapper.dll, which needs Efinity's bin and
rem python311 directories on PATH; without them it fails with error 0x7e.
setlocal
call D:\Efinity\2026.1\bin\setup.bat >nul 2>&1
set "EFINITY_RISCV_TOOLCHAIN=D:/Efinity/efinity-riscv-ide-2026.1/toolchain/bin"
"%EFINITY_HOME%\python311\bin\python.exe" %*
exit /b %errorlevel%
