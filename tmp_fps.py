import serial, time, re, sys
port='COM11'
t0=time.time(); buf=b''
with serial.Serial(port,115200,timeout=0.2) as s:
    end=t0+20
    while time.time()<end:
        d=s.read(4096)
        if d: buf+=d
lines=[l for l in buf.decode('ascii','replace').splitlines() if 'SHMUP frame=' in l]
if len(lines)>=2:
    f=[int(re.search(r'frame=([0-9a-f]+)', l).group(1),16) for l in lines]
    dt=time.time()-t0
    print("reports=%d  first=%d last=%d  span=%d frames in %.1fs -> %.1f fps (reports every 120 frames => %.2fs/report)" % (len(lines), f[0], f[-1], f[-1]-f[0], dt, (f[-1]-f[0])/dt, dt/max(1,len(lines)-1)))
else:
    print("reports:", len(lines), lines[:3])
