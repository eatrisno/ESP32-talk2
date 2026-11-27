#!/usr/bin/env python3
import sys
import time
import serial
import threading

PORT1 = "/dev/cu.usbmodem5C830796231"
PORT2 = "/dev/cu.usbmodem5C830802551"

def listen(port, name, stop_evt):
    try:
        s = serial.Serial(port, 115200, timeout=0.1)
        s.dtr = False
        s.rts = False
        time.sleep(0.1)
        # Send a newline to wake console
        s.write(b"\r\n")
        while not stop_evt.is_set():
            line = s.readline().decode(errors="replace").strip()
            if line:
                print(f"[{name}] {line}", flush=True)
        s.close()
    except Exception as e:
        print(f"[{name}] Serial error: {e}", flush=True)

def main():
    duration = int(sys.argv[1]) if len(sys.argv) > 1 else 30
    print(f"=== MONITORING BOTH HEADSETS FOR {duration} SECONDS ===", flush=True)
    print("Press buttons on Headset 1 (Node 1) or Headset 2 (Node 2) now!\n", flush=True)
    
    stop_evt = threading.Event()
    t1 = threading.Thread(target=listen, args=(PORT1, "Headset 1 (Node 1)", stop_evt), daemon=True)
    t2 = threading.Thread(target=listen, args=(PORT2, "Headset 2 (Node 2)", stop_evt), daemon=True)
    t1.start()
    t2.start()

    try:
        time.sleep(duration)
    except KeyboardInterrupt:
        pass
    
    stop_evt.set()
    time.sleep(0.5)
    print("\n=== MONITOR FINISHED ===", flush=True)

if __name__ == "__main__":
    main()
