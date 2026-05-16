#!/usr/bin/env python3
"""
AmeriMine — end-to-end dev test driver.

Drives a board flashed with -D AMERIMINE_DEV_SERIAL_CFG=1 over the UART:

  1. Captures boot log to a file.
  2. Sends setssid / setpass / setwallet / commit.
  3. After reboot, captures the mining session for N minutes.
  4. Parses the log for the milestone events that prove the firmware works
     end-to-end and prints a PASS/FAIL summary.

Usage:
    python e2e_dev_test.py <PORT> <SSID> <PASS> <BTC_WALLET> [--minutes N]

Example:
    python e2e_dev_test.py COM3 "My WiFi" "wifipass1" 3CvT...  --minutes 8

The credentials are NOT logged anywhere except the device's own NVS. They
are read from argv and held only in memory for the duration of the run.
The captured log file (e2e_dev_test.log) excludes anything that resembles
a password line.
"""
import argparse
import os
import re
import sys
import threading
import time
from datetime import datetime, timezone

try:
    import serial
except ImportError:
    print("ERROR: pyserial not installed. run:  pip install pyserial", file=sys.stderr)
    sys.exit(2)


LOG_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       "..", "build_e2e_session.log")
LOG_PATH = os.path.normpath(LOG_PATH)


def now_iso():
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


class SerialReader:
    """Background reader: pulls bytes from serial, decodes, lines go to a buffer
    and to the log file. The main thread polls the buffer with `wait_for`."""

    def __init__(self, ser, logfile, redact_patterns=None):
        self.ser = ser
        self.log = logfile
        self.buffer = []  # list[str]   each is a full line
        self.lock = threading.Lock()
        self.alive = True
        self.redact_patterns = redact_patterns or []
        self.partial = b""

    def _scrub(self, line):
        for pat in self.redact_patterns:
            line = re.sub(pat, "<REDACTED>", line)
        return line

    def run(self):
        while self.alive:
            try:
                data = self.ser.read(4096)
            except serial.SerialException as e:
                self.log.write(f"[reader] SerialException: {e}\n")
                self.log.flush()
                time.sleep(0.5)
                continue
            if not data:
                continue
            self.partial += data
            while b"\n" in self.partial:
                idx = self.partial.index(b"\n")
                raw, self.partial = self.partial[:idx], self.partial[idx + 1:]
                try:
                    line = raw.decode("utf-8", errors="replace").rstrip("\r")
                except Exception:
                    line = repr(raw)
                line = self._scrub(line)
                ts = now_iso()
                stamped = f"{ts}  {line}"
                self.log.write(stamped + "\n")
                self.log.flush()
                print(stamped)
                with self.lock:
                    self.buffer.append(line)

    def wait_for(self, pattern, timeout):
        """Block until a line matching the regex appears, or timeout. Returns
        the matching line or None."""
        rx = re.compile(pattern)
        deadline = time.time() + timeout
        already_checked = 0
        while time.time() < deadline:
            with self.lock:
                buf = list(self.buffer[already_checked:])
                already_checked = len(self.buffer)
            for line in buf:
                if rx.search(line):
                    return line
            time.sleep(0.1)
        return None


def main():
    p = argparse.ArgumentParser(description="AmeriMine E2E dev test driver")
    p.add_argument("port", help="serial port (COM3, /dev/ttyUSB0, ...)")
    p.add_argument("ssid", help="WiFi SSID")
    p.add_argument("password", help="WiFi password")
    p.add_argument("wallet", help="BTC wallet address")
    p.add_argument("--minutes", type=int, default=8,
                   help="post-commit mining capture duration (default 8)")
    p.add_argument("--baud", type=int, default=115200)
    args = p.parse_args()

    print(f"[driver] opening {args.port} @ {args.baud}")
    ser = serial.Serial(args.port, args.baud, timeout=0.2)
    time.sleep(0.5)
    ser.reset_input_buffer()

    redact = [
        re.escape(args.password),
        # leave SSID visible — useful for debugging — and the wallet is public
    ]
    with open(LOG_PATH, "w", encoding="utf-8") as logfile:
        logfile.write(f"# AmeriMine E2E dev test  port={args.port}  minutes={args.minutes}\n")
        logfile.write(f"# started: {now_iso()}\n\n")
        reader = SerialReader(ser, logfile, redact_patterns=redact)
        t = threading.Thread(target=reader.run, daemon=True)
        t.start()

        # ---- Phase 1: wait for boot banner ----
        print("[driver] waiting for boot banner (15s)...")
        boot = reader.wait_for(r"\[BOOT\] Starting", timeout=15)
        if not boot:
            print("[driver] WARN: did not see [BOOT] Starting in 15s — continuing anyway")

        # Wait for dev-mode prompt
        print("[driver] waiting for dev-mode prompt (15s)...")
        prompt = reader.wait_for(r"AmeriMine SERIAL CONFIG ACTIVE", timeout=15)
        if not prompt:
            print("[driver] FAIL: dev-mode prompt not seen — is firmware built with -D AMERIMINE_DEV_SERIAL_CFG=1?")
            reader.alive = False
            ser.close()
            sys.exit(1)

        # Small settle pause to let the device print "[DEV] Type 'help'"
        time.sleep(0.8)

        # ---- Phase 2: send commands ----
        def send(cmd, *, display=None):
            """Send `cmd` to the device. `display`, if given, is the version
            printed to the host stdout/log so we don't leak secrets."""
            shown = display if display is not None else cmd
            print(f"[driver] >>> {shown}")
            ser.write((cmd + "\n").encode("utf-8"))
            ser.flush()
            time.sleep(0.3)

        send(f"setssid {args.ssid}")
        reader.wait_for(r"\[DEV\] ssid set to:", timeout=3)
        # Don't echo the password to host stdout / log file.
        send(f"setpass {args.password}",
             display="setpass <REDACTED>")
        reader.wait_for(r"\[DEV\] pass set", timeout=3)
        send(f"setwallet {args.wallet}")
        ok = reader.wait_for(r"\[DEV\] wallet set:|\[DEV\] setwallet REJECTED", timeout=3)
        if ok and "REJECTED" in ok:
            print("[driver] FAIL: wallet rejected by firmware validation")
            reader.alive = False
            ser.close()
            sys.exit(1)
        send("show")
        time.sleep(0.5)
        send("commit")

        # ---- Phase 3: post-commit reboot + mining ----
        print(f"[driver] commit sent. capturing for {args.minutes} minute(s)...")
        deadline = time.time() + args.minutes * 60

        checkpoints = {
            "Boot after commit":  (r"\[BOOT\] Starting",     None),
            "WiFi connected":     (r"\[WIFI\] Connected|\[WIFI\] Got IP", None),
            "Pool connected":     (r"\[STRATUM\] (Connected|Subscribed|Authorized)", None),
            "First mining job":   (r"\[STRATUM\] .* job|mining\.notify", None),
            "First share found":  (r"Share found|\[SHARE\]", None),
            "First share accept": (r"Share accepted|accepted=true", None),
            "Hashrate ramp":      (r"KH/s|H/s", None),
            "Watchdog armed":     (r"\[WATCHDOG\] Armed at h=", None),
        }
        for label, (pat, _) in list(checkpoints.items()):
            line = reader.wait_for(pat, timeout=max(5, int(deadline - time.time())))
            if line:
                checkpoints[label] = (pat, line)
                print(f"[driver] ✓ {label}")
            else:
                print(f"[driver] ✗ {label} (not seen within window)")
                break  # don't wait for later milestones if earlier missed

        # Drain remaining time so we collect a full hashrate sample window.
        while time.time() < deadline:
            time.sleep(1)

        # ---- Phase 4: report ----
        print()
        print("============================================================")
        print("                  E2E TEST FINAL REPORT")
        print("============================================================")
        print(f"Duration: {args.minutes} min  Log: {LOG_PATH}")
        print()
        all_pass = True
        for label, (_, line) in checkpoints.items():
            mark = "PASS" if line else "FAIL"
            if not line:
                all_pass = False
            print(f"  {mark:4}  {label}")
            if line:
                print(f"          -> {line.strip()}")
        print()

        # Crash / panic scan
        with reader.lock:
            full = list(reader.buffer)
        bad_patterns = [
            (r"Guru Meditation",                "PANIC — Guru Meditation"),
            (r"Backtrace:",                     "PANIC — backtrace"),
            (r"abort\(\)",                      "abort()"),
            (r"\[SAFETY\] Battery detected",    "Battery safety lockout"),
            (r"\[WATCHDOG\] hashes stalled",    "Mining watchdog tripped"),
            (r"E \(\d+\)",                      "ESP-IDF error log"),
        ]
        flagged = []
        for line in full:
            for pat, desc in bad_patterns:
                if re.search(pat, line):
                    flagged.append((desc, line.strip()))
                    break
        if flagged:
            all_pass = False
            print("  WARN  flagged log lines:")
            for d, l in flagged[:10]:
                print(f"          [{d}] {l}")
            if len(flagged) > 10:
                print(f"          (and {len(flagged) - 10} more — see log)")
        else:
            print("  PASS  no panic / crash / safety lockout lines")

        # Extract hashrate samples
        hr_samples = []
        hr_rx = re.compile(r"(\d+(?:\.\d+)?)\s*KH/s")
        for line in full:
            m = hr_rx.search(line)
            if m:
                try:
                    hr_samples.append(float(m.group(1)))
                except ValueError:
                    pass
        if hr_samples:
            avg = sum(hr_samples) / len(hr_samples)
            mx = max(hr_samples)
            print(f"  HR    samples={len(hr_samples)}  avg={avg:.1f} KH/s  peak={mx:.1f} KH/s")
            if avg < 600:
                print(f"  WARN  average hashrate {avg:.1f} below 600 KH/s — regression?")
                all_pass = False
        else:
            print("  WARN  no KH/s samples seen — pool not connected?")

        print("============================================================")
        print(f"  OVERALL: {'PASS' if all_pass else 'FAIL'}")
        print("============================================================")

        reader.alive = False
        ser.close()
        sys.exit(0 if all_pass else 1)


if __name__ == "__main__":
    main()
