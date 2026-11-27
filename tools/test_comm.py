#!/usr/bin/env python3
"""Simultaneous test of two Walkie-Talkie nodes.
Opens both serial ports, waits for them to settle, then exercises two-way PTT.
"""
import sys
import time
import serial
import threading

PORT_NODE1 = "/dev/cu.usbmodem5C830796231"
PORT_NODE2 = "/dev/cu.usbmodem5C830802551"

def reader_thread(s, name, stop_evt):
    while not stop_evt.is_set():
        try:
            line = s.readline()
            if line:
                text = line.decode(errors="replace").strip()
                if text:
                    print(f"[{name}] {text}")
        except Exception:
            break

def wait_for_prompt(s, name, timeout=8):
    end = time.time() + timeout
    while time.time() < end:
        s.write(b"\r")
        time.sleep(0.5)
        d = s.read(1024).decode(errors="replace")
        if "wt>" in d:
            print(f"[{name}] Ready (prompt received)")
            return True
    return False

def main():
    print(f"Opening Node 1 ({PORT_NODE1}) and Node 2 ({PORT_NODE2})...")
    s1 = serial.Serial(PORT_NODE1, 115200, timeout=0.2)
    s2 = serial.Serial(PORT_NODE2, 115200, timeout=0.2)
    s1.dtr = False; s1.rts = False
    s2.dtr = False; s2.rts = False

    time.sleep(1)
    if not wait_for_prompt(s1, "Node1", timeout=10):
        print("Error: Node1 prompt not found")
    if not wait_for_prompt(s2, "Node2", timeout=10):
        print("Error: Node2 prompt not found")

    print("\nWaiting 4s for USB audio enumeration on both nodes...")
    time.sleep(4)

    stop_evt = threading.Event()
    t1 = threading.Thread(target=reader_thread, args=(s1, "Node1", stop_evt), daemon=True)
    t2 = threading.Thread(target=reader_thread, args=(s2, "Node2", stop_evt), daemon=True)
    t1.start()
    t2.start()

    time.sleep(1)
    print("\n=== TEST 1: Node 2 TALK ON (transmitting 2s to Node 1) ===")
    s2.write(b"talk on\r")
    time.sleep(2)
    print("\n=== TEST 1: Node 2 TALK OFF (release) ===")
    s2.write(b"talk off\r")
    time.sleep(1.5)

    print("\n=== Querying Node 1 stats ===")
    s1.write(b"stats\r")
    time.sleep(1.5)

    print("\n=== TEST 2: Node 1 TALK ON (transmitting 2s to Node 2) ===")
    s1.write(b"talk on\r")
    time.sleep(2)
    print("\n=== TEST 2: Node 1 TALK OFF (release) ===")
    s1.write(b"talk off\r")
    time.sleep(1.5)

    print("\n=== Querying Node 2 stats ===")
    s2.write(b"stats\r")
    time.sleep(1.5)

    stop_evt.set()
    s1.close()
    s2.close()
    print("\n=== Two-way Test Complete ===")

if __name__ == "__main__":
    main()
