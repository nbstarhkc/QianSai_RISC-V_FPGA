import subprocess, os
M=r'D:\Efinity\2026.1\pgm\bin\multi_image_merger.py'
out=os.path.join(os.getcwd(),'firmware','build','qb_combined.hex')
cmd=['python',M,'-m','generic_comb_image',
     '-ifile', os.path.join(os.getcwd(),'outflow','riscv_hdmi.hex'), '-iaddr','0x00',
     '-ifile', os.path.join(os.getcwd(),'firmware','build','qb_flash.hex'), '-iaddr','0x380000',
     '-o', out]
print(' '.join(cmd))
r=subprocess.run(cmd, capture_output=True, text=True, errors='replace', timeout=300)
print((r.stdout+r.stderr)[:1500])
print('exists:', os.path.exists(out), os.path.getsize(out) if os.path.exists(out) else 0)
