# -*- coding: utf-8 -*-
"""写一个可移植的键盘控制启动器（CRLF、无 BOM），并用 --selftest 实测它能跑。"""
import io
import os
import subprocess

BS = chr(92)
dst = os.path.join("tools", "键盘控制_start_keyboard.bat")
lines = [
    "@echo off",
    "rem 键盘控制启动器（可移植版：用 %~dp0 定位同目录的 rr_keyboard.py）",
    "rem 双击即用；也可以命令行传参，例如： 键盘控制_start_keyboard.bat --port COM5",
    "chcp 65001 >nul",
    "set PY=python",
    "if exist \"C:" + BS + "Users" + BS + "Eren_change" + BS + "miniconda3" + BS + "python.exe\" "
    "set PY=C:" + BS + "Users" + BS + "Eren_change" + BS + "miniconda3" + BS + "python.exe",
    "if not exist \"%~dp0rr_keyboard.py\" goto noscript",
    "title rRootage keyboard control",
    "\"%PY%\" \"%~dp0rr_keyboard.py\" %*",
    "set RC=%ERRORLEVEL%",
    "if not \"%RC%\"==\"0\" goto failed",
    "goto :eof",
    ":noscript",
    "echo [ERROR] 找不到 rr_keyboard.py（它应与本 .bat 在同一目录）",
    "pause",
    "goto :eof",
    ":failed",
    "echo.",
    "echo [exit code %RC%] 出错了，把上面的信息发给我。",
    "pause",
    "goto :eof",
]
with open(dst, "wb") as f:
    f.write(("\r\n".join(lines) + "\r\n").encode("utf-8"))
print("写好:", dst, os.path.getsize(dst), "B")

r = subprocess.run(["cmd", "/d", "/c", dst.replace("/", BS) + " --selftest"],
                   capture_output=True, text=True, errors="replace", timeout=60)
print("退出码:", r.returncode)
tail = [l for l in (r.stdout + r.stderr).splitlines() if l.strip()][-4:]
for l in tail:
    print("  " + l)
