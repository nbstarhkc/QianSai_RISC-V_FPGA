@echo off
setlocal
if not defined EFINITY_HOME set "EFINITY_HOME=E:\Efinity"
if not defined EFINITY_RISCV_TOOLCHAIN set "EFINITY_RISCV_TOOLCHAIN=E:\RISCV\toolchain\bin"
call "%EFINITY_HOME%\bin\setup.bat"
if errorlevel 1 exit /b %errorlevel%
cd /d "%~dp0.."
%*
exit /b %errorlevel%
