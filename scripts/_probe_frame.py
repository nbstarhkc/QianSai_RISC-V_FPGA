import sys, time
sys.argv=["v","--port","COM22"]
sys.path.insert(0,"scripts")
import game_shell as g
import serial
fr=g.Framer()
port=serial.Serial("COM22",230400,timeout=0.05)
time.sleep(0.5); port.reset_input_buffer()
port.write(b'P')
total=0; t0=time.monotonic()
while time.monotonic()-t0<3.0:
    d=port.read(4096)
    if d:
        total+=len(d)
        fr.feed(d,port)
port.close()
print("bytes:", total, "| frames saved:", fr.saved)
