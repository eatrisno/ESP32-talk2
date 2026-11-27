#!/usr/bin/env python3
"""Summarise range-test output (CSV lines `t_ms,seq,rssi_local,rssi_remote,rx_count,lost,batt_mv`).

  python tools/rangelog.py [--window 10] < logs/walk1.log

Prints one row per time window: pings sent (from seq span incl. unanswered), pongs received,
round-trip loss, and RSSI both directions. Non-CSV lines are ignored.
"""
import argparse, csv, sys

FIELDS = ["t_ms", "seq", "rssi_local", "rssi_remote", "rx_count", "lost", "batt_mv"]
PING_MS = 200


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--window", type=float, default=10.0, help="seconds per row")
    a = ap.parse_args()

    rows = []
    for row in csv.reader(sys.stdin):
        if len(row) != len(FIELDS):
            continue
        try:
            rows.append(dict(zip(FIELDS, (int(x) for x in row))))
        except ValueError:
            continue
    if not rows:
        print("no range-test rows found")
        return 1

    t0 = rows[0]["t_ms"]
    win_ms = a.window * 1000
    expected_per_win = win_ms / PING_MS
    print(f"{len(rows)} pongs parsed, window {a.window:g} s (≈{expected_per_win:.0f} pings each)")
    print(f"{'t[s]':>6} {'pongs':>5} {'loss%':>6} {'rssi_loc avg/min':>17} {'rssi_rem avg/min':>17}")
    i = 0
    while i < len(rows):
        start = t0 + int((rows[i]["t_ms"] - t0) // win_ms * win_ms)
        w = []
        while i < len(rows) and rows[i]["t_ms"] < start + win_ms:
            w.append(rows[i]); i += 1
        partial = i >= len(rows) and w[-1]["t_ms"] - start < win_ms - PING_MS
        span_ms = (w[-1]["t_ms"] - w[0]["t_ms"] + PING_MS) if partial else win_ms   # last window may be partial
        loss = max(0.0, 100.0 * (1 - len(w) / max(1.0, span_ms / PING_MS)))
        rl = [r["rssi_local"] for r in w]; rr = [r["rssi_remote"] for r in w]
        print(f"{(start - t0) / 1000:6.0f} {len(w):5d} {loss:6.1f} "
              f"{sum(rl) / len(rl):9.1f} /{min(rl):4d}   {sum(rr) / len(rr):9.1f} /{min(rr):4d}")
    first, last = rows[0], rows[-1]
    sent = last["seq"] - first["seq"] + 1
    print(f"total: {len(rows)}/{sent} pongs over seq {first['seq']}..{last['seq']} "
          f"= {100.0 * (1 - len(rows) / sent):.1f} % round-trip loss; "
          f"remote heard {last['rx_count']} pings")
    print("note: windows with no pongs at all are not shown (link fully lost).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
