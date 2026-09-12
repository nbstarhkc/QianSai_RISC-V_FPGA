import subprocess, os
M=r'D:\Efinity\2026.1\pgm\bin\multi_image_merger.py'
r=subprocess.run(['python', M, '--help'], capture_output=True, text=True, errors='replace', timeout=120)
print((r.stdout+r.stderr)[:1200])
