@echo off
chcp 65001 >nul
rem ============================================================================
rem  幸存者：肉鸽生存 - keyboard window launcher.
rem
rem  Double-click this file to start playing. It opens the keyboard window, which
rem  forwards your key state to the board over UART. Watch the game on the HDMI
rem  monitor; the window only carries input.
rem
rem  Finds a Python that has BOTH tkinter and pyserial, trying in order:
rem    C:\Python314\python.exe, python, py, then Efinity's bundled python311.
rem  If none works it says exactly what to install.
rem
rem  Pass --load to also JTAG-program the bitstream first, e.g.:
rem      Play.bat --load
rem ============================================================================
setlocal
cd /d "%~dp0"

set PYEXE=
call :try "C:\Python314\python.exe"
call :try "python"
call :try "py"
if not defined PYEXE if defined EFINITY_HOME call :tryefinity

if not defined PYEXE (
  echo.
  echo   [!] 找不到同时安装 tkinter 和 pyserial 的 Python。
  echo.
  echo       安装完成后重新双击本文件：
  echo           python -m pip install pyserial
  echo       tkinter 随 python.org 官方安装包提供；若缺少，
  echo       请重新安装 Python 并勾选 "tcl/tk" 选项。
  echo.
  pause
  exit /b 1
)

echo 正在打开中文键盘控制窗口……
"%PYEXE%" "%~dp0scripts\board_window.py" %*
if errorlevel 1 pause
exit /b 0

:try
if defined PYEXE exit /b 0
"%~1" -c "import tkinter,serial" >nul 2>&1
if not errorlevel 1 set PYEXE=%~1
exit /b 0

:tryefinity
call "%EFINITY_HOME%\bin\setup.bat" >nul 2>&1
"%EFINITY_HOME%\python311\bin\python.exe" -c "import tkinter,serial" >nul 2>&1
if not errorlevel 1 set PYEXE=%EFINITY_HOME%\python311\bin\python.exe
exit /b 0
