import time
import serial

port = "COM22"
baud = 230400

print(f"Connecting to {port} @ {baud}...")
with serial.Serial(port, baud, timeout=0.5) as s:
    time.sleep(0.1)
    # Read any startup banner
    data = s.read(1024)
    if data:
        print("[UART RX INITIAL]:", data.decode('ascii', errors='replace'))
    
    # Send 'd' to switch to next game
    print("Sending 'd' (Switch to Game 2: Thunder Fighter)...")
    s.write(b'd')
    time.sleep(0.2)
    rx = s.read(1024)
    if rx:
        print("[UART RX]:", rx.decode('ascii', errors='replace'))
        
    # Send 'f' to launch game
    print("Sending 'f' (Launch Game)...")
    s.write(b'f')
    time.sleep(0.5)
    rx = s.read(1024)
    if rx:
        print("[UART RX]:", rx.decode('ascii', errors='replace'))
        
    # Send 'q' to exit back to Hub
    print("Sending 'q' (Return to Hub)...")
    s.write(b'q')
    time.sleep(0.5)
    rx = s.read(1024)
    if rx:
        print("[UART RX]:", rx.decode('ascii', errors='replace'))
