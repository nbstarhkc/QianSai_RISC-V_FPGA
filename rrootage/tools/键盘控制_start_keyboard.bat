@echo off
rem 键盘控制启动器（可移植版：用 %~dp0 定位同目录的 rr_keyboard.py）
rem 双击即用；也可以命令行传参，例如： 键盘控制_start_keyboard.bat --port COM5
chcp 65001 >nul
set PY=python
if exist "C:\Users\Eren_change\miniconda3\python.exe" set PY=C:\Users\Eren_change\miniconda3\python.exe
if not exist "%~dp0rr_keyboard.py" goto noscript
title rRootage keyboard control
"%PY%" "%~dp0rr_keyboard.py" %*
set RC=%ERRORLEVEL%
if not "%RC%"=="0" goto failed
goto :eof
:noscript
echo [ERROR] 找不到 rr_keyboard.py（它应与本 .bat 在同一目录）
pause
goto :eof
:failed
echo.
echo [exit code %RC%] 出错了，把上面的信息发给我。
pause
goto :eof
