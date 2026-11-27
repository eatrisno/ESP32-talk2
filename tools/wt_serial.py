#!/usr/bin/env python3
"""Send console commands to a walkie-talkie node and capture output (no reset on open).

  wt_serial.py -p /dev/cu.usbmodemXXXX -c "info" -c "stats" -t 2
  wt_serial.py -p PORT -c "rangetest on" -t 210 -c "rangetest off" -t 1 > run.log

Each -t applies after the preceding -c: wait/collect that many seconds.
"""
import argparse, sys, time
import serial

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-p", "--port", required=True)
    ap.add_argument("-c", "--cmd", action="append", default=[])
    ap.add_argument("-t", "--wait", action="append", type=float, default=[])
    ap.add_argument("--reset", action="store_true", help="hard-reset the chip first")
    ap.add_argument("--settle", type=float, default=3.0,
                    help="seconds between console pokes while waiting for the prompt")
    ap.add_argument("-q", "--quiet-boot", action="store_true", help="do not print boot output")
    a = ap.parse_args()

    s = serial.Serial()
    s.port, s.baudrate, s.timeout = a.port, 115200, 0.1
    s.dtr = False
    s.rts = False
    s.open()
    if a.reset:
        s.rts = True; time.sleep(0.1); s.rts = False

    def collect(secs):
        end = time.time() + secs
        while time.time() < end:
            d = s.read(4096)
            if d:
                try:
                    sys.stdout.write(d.decode(errors="replace").replace("\r", ""))
                    sys.stdout.flush()
                except BrokenPipeError:
                    sys.exit(0)

    # The first I/O after opening may reset the S3 (macOS + USB-Serial-JTAG). Poke the console
    # and wait until a "wt> " prompt shows up, so commands are never sent mid-boot.
    buf = ""
    end = time.time() + 12
    next_poke = 0
    while time.time() < end and "wt> " not in buf:
        if time.time() >= next_poke:
            s.write(b"\r")
            next_poke = time.time() + a.settle
        d = s.read(4096).decode(errors="replace").replace("\r", "")
        buf += d
        if d and not a.quiet_boot:
            sys.stdout.write(d)
    if "wt> " not in buf:
        sys.stderr.write("wt_serial: no 'wt>' prompt within 12 s\n")
        sys.exit(2)
    time.sleep(0.3)
    s.reset_input_buffer()

    waits = a.wait + [1.0] * (len(a.cmd) - len(a.wait))
    for cmd, w in zip(a.cmd, waits):
        s.write((cmd + "\r").encode())
        collect(w)
    if not a.cmd:
        collect(a.wait[0] if a.wait else 5)

if __name__ == "__main__":
    main()
