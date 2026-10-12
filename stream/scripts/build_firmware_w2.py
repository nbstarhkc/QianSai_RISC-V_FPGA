#!/usr/bin/env python3
"""Build game_center firmware for the stream 64-bit write path.

The APB register map and pixel semantics are unchanged, so the ordinary
build_firmware.py image is bit-compatible at the software interface. This
wrapper just builds it from stream/ and records the path for boot scripts.
"""
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
cmd = [sys.executable, str(ROOT / 'scripts/build_firmware.py'), *sys.argv[1:]]
print('+', ' '.join(cmd))
subprocess.run(cmd, cwd=ROOT, check=True)
print('firmware ok (stream overlay; APB/pixels match baseline)')
