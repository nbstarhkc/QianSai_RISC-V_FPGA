@echo off
rem Wrapper so the game companion tool runs inside the Efinity environment
rem (setup.bat provides PYTHONHOME/pyserial the same way run_on_board.py needs).
call "%EFINITY_HOME%\bin\setup.bat"
"%EFINITY_HOME%\python311\bin\python.exe" "%~dp0game_shell.py" %*
