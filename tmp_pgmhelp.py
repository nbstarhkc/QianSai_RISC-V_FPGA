import subprocess
r = subprocess.run(['cmd','/d','/c',r'D:\Efinity\2026.1\pgm\bin\ftdi_pgm.bat','--help'],
                   capture_output=True, text=True, errors='replace', timeout=120)
print((r.stdout + r.stderr)[:4000])
