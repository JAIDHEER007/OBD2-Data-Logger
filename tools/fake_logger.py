#!/usr/bin/env python3
"""Fake logger on a pseudo-terminal, for testing the PC tools without hardware.

Implements the console link of DS3231_rtc_uart/docs/PROTOCOL.md section 2:
HELLO, TIME, RTC, SYNC, DF, LS, GET, RM, KT START, K, KT STOP. The SD card is a dict in memory.

CLI:   fake_logger.py [--drop 10,25] [--source NTP] [--sd FAIL]
       Prints the slave path (e.g. /dev/pts/5) on stdout, then serves until Ctrl-C.
       Point a tool at it:  keytest.py --port /dev/pts/5 --count 50 --interval-ms 2
Python: fl = FakeLogger(drop={10, 25}); fl.start(); ... use fl.path ...; fl.stop()
        --drop / drop = 1-based indexes of received K lines that are silently not stored
        (simulates lost keys; the logger's count reflects what was stored).
        fl.files is the in-memory SD ({path: bytes}).
"""
import argparse
import os
import re
import select
import threading
import time
import tty
import zlib
from datetime import datetime, timezone


def iso_ms(dt=None):
    dt = dt or datetime.now(timezone.utc)
    return dt.strftime("%Y-%m-%dT%H:%M:%S.") + "%03dZ" % (dt.microsecond // 1000)


class FakeLogger:
    def __init__(self, drop=(), source="NTP", sd="OK"):
        self.drop, self.source, self.sd = set(drop), source, sd
        self.files = {}
        self.master, self.slave = os.openpty()
        tty.setraw(self.slave)          # no echo / line editing on our side
        self.path = os.ttyname(self.slave)
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._kt = None                 # dict while key test is active

    def start(self):
        self._thread.start()
        return self

    def stop(self):
        self._stop.set()
        self._thread.join(2)
        os.close(self.master)
        os.close(self.slave)

    def _w(self, s):
        os.write(self.master, s if isinstance(s, bytes) else s.encode())

    def _run(self):
        buf = b""
        while not self._stop.is_set():
            r, _, _ = select.select([self.master], [], [], 0.05)
            if not r:
                continue
            try:
                buf += os.read(self.master, 4096)
            except OSError:
                return
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                self._handle(raw.rstrip(b"\r").decode("ascii", "replace"), time.time())

    def _handle(self, line, rx_time):
        parts = line.split()
        if not parts:
            return
        cmd = parts[0]
        kt = self._kt
        if cmd == "K":
            if kt is None:
                return
            if len(parts) != 2 or not re.fullmatch(r"[0-9a-f]{1,64}", parts[1]):
                kt["bad"] += 1
                return
            kt["n_rx"] += 1
            if kt["n_rx"] in self.drop:
                return
            kt["count"] += 1
            ts = iso_ms(datetime.fromtimestamp(rx_time, timezone.utc))
            kt["rows"].append("%d,%s,%s,%s\n" % (kt["count"], parts[1], ts, self.source))
            return
        if kt is not None and cmd not in ("KT", "TIME", "HELLO"):
            self._w("ERR %s busy\n" % cmd)
            return
        if cmd == "HELLO":
            self._w("# fake debug line\n")
            self._w("OK HELLO fw=fake-1.0 source=%s time=%s sd=%s bridge=RTC_OK\n" % (self.source, iso_ms(), self.sd))
        elif cmd == "TIME":
            self._w("OK TIME %s source=%s\n" % (iso_ms(), self.source))
        elif cmd == "RTC":
            self._w("OK RTC %s status=OK sys_minus_rtc_ms=1\n" % iso_ms()[:19] + "Z")
        elif cmd == "SYNC":
            self._w("OK SYNC source=%s ntp=OK rtc_set=OK sys_minus_rtc_ms=1\n" % self.source)
        elif cmd == "DF":
            self._w("OK DF type=SDHC fs=FAT32 total_mb=30000 used_mb=%d\n" % (len(self.files)))
        elif cmd == "LS":
            d = (parts[1] if len(parts) > 1 else "/").rstrip("/") or ""
            ents = []
            dirs = set()
            for p, data in sorted(self.files.items()):
                if p.startswith(d + "/"):
                    rest = p[len(d) + 1:]
                    if "/" in rest:
                        dirs.add(d + "/" + rest.split("/")[0])
                    else:
                        ents.append("F %s %d\n" % (p, len(data)))
            self._w("OK LS %s\n" % (d or "/"))
            for x in sorted(dirs):
                self._w("D %s\n" % x)
            for e in ents:
                self._w(e)
            self._w("END LS count=%d\n" % (len(dirs) + len(ents)))
        elif cmd == "GET":
            p = parts[1] if len(parts) > 1 else ""
            if ".." in p:
                self._w("ERR GET badpath\n")
            elif p not in self.files:
                self._w("ERR GET notfound\n")
            else:
                data = self.files[p]
                self._w("OK GET %s size=%d\n" % (p, len(data)))
                self._w(data)
                self._w("\nEND GET crc32=%08X\n" % (zlib.crc32(data) & 0xFFFFFFFF))
        elif cmd == "RM":
            p = parts[1] if len(parts) > 1 else ""
            if p in self.files:
                del self.files[p]
                self._w("OK RM %s\n" % p)
            else:
                self._w("ERR RM notfound\n")
        elif cmd == "KT" and len(parts) >= 2 and parts[1] == "START":
            rid = parts[2] if len(parts) > 2 else ""
            path = "/keytest/%s.csv" % rid
            if kt is not None:
                self._w("ERR KT active\n")
            elif not re.fullmatch(r"[A-Za-z0-9_-]{1,32}", rid):
                self._w("ERR KT badarg\n")
            elif path in self.files:
                self._w("ERR KT exists\n")
            else:
                self._kt = {"path": path, "n_rx": 0, "count": 0, "bad": 0, "rows": []}
                self._w("OK KT START path=%s source=%s\n" % (path, self.source))
        elif cmd == "KT" and len(parts) >= 2 and parts[1] == "STOP":
            if kt is None:
                self._w("ERR KT notactive\n")
            else:
                self.files[kt["path"]] = ("seq,key,logger_utc,source\n" + "".join(kt["rows"])).encode()
                self._kt = None
                self._w("OK KT STOP count=%d bad=%d rx_overflow=0 path=%s\n" % (kt["count"], kt["bad"], kt["path"]))
        else:
            self._w("ERR %s unknown\n" % cmd)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--drop", default="", help="comma list of 1-based K line indexes to drop")
    ap.add_argument("--source", default="NTP", choices=["NTP", "RTC", "NONE"])
    ap.add_argument("--sd", default="OK", choices=["OK", "FAIL"])
    a = ap.parse_args()
    fl = FakeLogger({int(x) for x in a.drop.split(",") if x}, a.source, a.sd).start()
    print(fl.path, flush=True)
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        fl.stop()


if __name__ == "__main__":
    main()
