# one-shot: reload, read px via serial, hold LEFT 2.5s, read px again
import sys, time, re
sys.argv=["v","--port","COM22"]
sys.path.insert(0,"scripts")
import game_shell as g
g.jtag_load()
import serial
fr=g.Framer()
port=serial.Serial("COM22",230400,timeout=0.05)
time.sleep(1.0); port.reset_input_buffer()
pos={"x":None}
def pump(sec):
    end=time.monotonic()+sec
    while time.monotonic()<end:
        d=port.read(4096)
        if not d: continue
        fr.feed(d,port)
        for m in re.finditer(rb" px=([0-9a-f]{8})", d):
            pos["x"]=int(m.group(1),16)
def mask(m): port.write(b'*'+bytes([m]))
pump(2.5); before=pos["x"]
mask(1); pump(2.5)                   # hold LEFT 2.5s
mask(0); pump(1.0); after=pos["x"]
port.close()
print("PX before=%s after=%s" % (before,after))
if before is not None and after is not None:
    print("VERDICT:", "MOVED ✓" if after<before else "NO MOVEMENT ✗")
