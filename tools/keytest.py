#!/usr/bin/env python3
"""Key test: send unique random keys to the logger, fetch what it stored on the SD card, compare.

Online:   keytest.py --port /dev/serial/by-id/usb-...-port0 [--count 500 --interval-ms 20]
Offline:  keytest.py --sd-file logged.csv --sent sent.csv     (no port is opened)

Output goes to <out-dir>/<run_id>/ : sent.csv, logged.csv, report.md (never overwrites a run).
Exit codes: 0 PASS, 1 FAIL, 2 usage/connection error.

Notes on the comparison
- diff_ms = logger_utc - pc_utc per key. It includes the USB-serial latency and the logger's loop
  latency, and is only meaningful when both clocks are NTP-synced.
- Out-of-order = number of inversions: pairs of matched keys whose order in the logger file
  (by seq) differs from the order they were sent. 0 means identical relative order.
- Duplicates: a key appearing more than once in logged.csv. Diff stats use the first occurrence.
"""
import argparse
import bisect
import csv
import io
import math
import os
import secrets
import shutil
import statistics
import subprocess
import sys
import time
from collections import Counter
from dataclasses import dataclass, field
from datetime import datetime, timedelta, timezone

EPOCH = datetime(1970, 1, 1, tzinfo=timezone.utc)
SENT_COLS = ["seq", "key", "pc_utc"]


# ---------------------------------------------------------------- pure logic
def iso_utc_ms(dt):
    return dt.strftime("%Y-%m-%dT%H:%M:%S.") + "%03dZ" % (dt.microsecond // 1000)


def parse_iso_ms(s):
    """'YYYY-MM-DDTHH:MM:SS.mmmZ' -> integer ms since the epoch (ValueError if malformed)."""
    dt = datetime.strptime(s.strip(), "%Y-%m-%dT%H:%M:%S.%fZ").replace(tzinfo=timezone.utc)
    return (dt - EPOCH) // timedelta(milliseconds=1)


def read_csv_rows(text, required):
    """Parse CSV text. Returns (rows, malformed_count). Rows lacking a required column are malformed."""
    rows, bad = [], 0
    reader = csv.DictReader(io.StringIO(text))
    for r in reader:
        if any(r.get(c) in (None, "") for c in required):
            bad += 1
        else:
            rows.append({k: (v or "").strip() for k, v in r.items() if k is not None})
    return rows, bad


def count_inversions(seq):
    """Number of pairs i<j with seq[i] > seq[j] (O(n log n), Fenwick-free via sorted list insert)."""
    inv, seen = 0, []
    for v in seq:
        inv += len(seen) - bisect.bisect_right(seen, v)
        bisect.insort(seen, v)
    return inv


def stats(values):
    if not values:
        return None
    s = sorted(values)
    return {
        "n": len(s), "min": s[0], "max": s[-1],
        "mean": statistics.fmean(s), "median": statistics.median(s),
        "p95": s[max(0, math.ceil(0.95 * len(s)) - 1)],   # nearest rank
        "stddev": statistics.stdev(s) if len(s) > 1 else 0.0,
    }


@dataclass
class Result:
    sent_total: int = 0
    logged_total: int = 0
    matched: int = 0
    missing: list = field(default_factory=list)       # keys, sent order
    unexpected: list = field(default_factory=list)    # keys, logged order
    duplicates: dict = field(default_factory=dict)    # key -> occurrences (>1) in logged
    out_of_order: int = 0                              # inversions
    diffs: list = field(default_factory=list)         # (key, logged_seq, diff_ms)
    diff_stats: dict = None
    histogram: dict = field(default_factory=dict)     # bucket start ms -> count
    sources: dict = field(default_factory=dict)       # source -> records
    source_none: int = 0
    unparsed_ts: int = 0


def compare(sent_rows, logged_rows):
    """sent_rows: dicts with seq,key,pc_utc. logged_rows: dicts with seq,key,logger_utc,source."""
    r = Result()
    r.sent_total, r.logged_total = len(sent_rows), len(logged_rows)
    sent_idx, sent_ms = {}, {}
    for i, row in enumerate(sent_rows):
        sent_idx.setdefault(row["key"], i)
        sent_ms.setdefault(row["key"], row.get("pc_utc", ""))

    def seqnum(row):
        try:
            return int(row.get("seq", ""))
        except ValueError:
            return 1 << 60
    ordered = sorted(enumerate(logged_rows), key=lambda t: (seqnum(t[1]), t[0]))
    ordered = [row for _, row in ordered]

    counts = Counter(row["key"] for row in ordered)
    r.duplicates = {k: c for k, c in counts.items() if c > 1}
    r.sources = dict(Counter(row.get("source", "") or "?" for row in ordered))
    r.source_none = r.sources.get("NONE", 0)

    first = {}
    for row in ordered:
        first.setdefault(row["key"], row)
    r.unexpected = [k for k in first if k not in sent_idx]
    r.missing = [row["key"] for row in sent_rows if row["key"] not in first]
    matched = [k for k in first if k in sent_idx]
    r.matched = len(matched)
    r.out_of_order = count_inversions([sent_idx[k] for k in matched])

    for k in matched:
        try:
            d = parse_iso_ms(first[k]["logger_utc"]) - parse_iso_ms(sent_ms[k])
        except (ValueError, KeyError):
            r.unparsed_ts += 1
            continue
        r.diffs.append((k, first[k].get("seq", ""), d))
    r.diff_stats = stats([d for _, _, d in r.diffs])
    for _, _, d in r.diffs:
        b = (d // 5) * 5
        r.histogram[b] = r.histogram.get(b, 0) + 1
    return r


def evaluate(result, meta):
    """Return (passed, reasons). Logger-reported values of None (offline mode) are not checked."""
    why = []
    if result.missing:
        why.append("%d missing keys" % len(result.missing))
    if result.unexpected:
        why.append("%d unexpected keys" % len(result.unexpected))
    if result.duplicates:
        why.append("%d duplicated keys" % len(result.duplicates))
    if meta.get("bad") not in (None, 0):
        why.append("logger bad=%s" % meta["bad"])
    if meta.get("rx_overflow") not in (None, 0):
        why.append("logger rx_overflow=%s" % meta["rx_overflow"])
    lc = meta.get("logger_count")
    if lc is not None and lc != result.sent_total:
        why.append("logger count %s != sent %d" % (lc, result.sent_total))
    if meta.get("malformed_rows"):
        why.append("%d malformed CSV rows" % meta["malformed_rows"])
    return (not why), why


def _f(x):
    return "%.2f" % x


def render_report(result, meta):
    passed, why = evaluate(result, meta)
    L = []
    a = L.append
    a("# Key test report: %s" % meta.get("run_id", "?"))
    a("")
    a("**Result: %s**%s" % ("PASS" if passed else "FAIL", "" if passed else " (" + "; ".join(why) + ")"))
    a("")
    a("## Run")
    a("")
    a("| Item | Value |")
    a("|---|---|")
    for label, k in [("Run ID", "run_id"), ("Port", "port"), ("Logger firmware", "fw"),
                     ("Logger clock source at start", "source"), ("PC NTP synchronized", "pc_ntp"), ("Logger reset before run", "reset"),
                     ("Keys planned", "count"), ("Interval (ms)", "interval_ms"),
                     ("Key bytes", "key_bytes"), ("Start (UTC)", "start_utc"), ("End (UTC)", "end_utc"),
                     ("Interrupted", "interrupted")]:
        a("| %s | %s |" % (label, meta.get(k, "n/a") if meta.get(k) is not None else "n/a"))
    a("")
    a("## Counts")
    a("")
    a("| Item | Value |")
    a("|---|---|")
    a("| Sent (PC) | %d |" % result.sent_total)
    a("| Logged rows (card) | %d |" % result.logged_total)
    a("| Matched | %d |" % result.matched)
    a("| Missing (sent, not logged) | %d |" % len(result.missing))
    a("| Unexpected (logged, never sent) | %d |" % len(result.unexpected))
    a("| Duplicated keys in log | %d |" % len(result.duplicates))
    a("| Out-of-order (inversions) | %d |" % result.out_of_order)
    a("| Logger `count` | %s |" % meta.get("logger_count", "n/a"))
    a("| Logger `bad` | %s |" % meta.get("bad", "n/a"))
    a("| Logger `rx_overflow` | %s |" % meta.get("rx_overflow", "n/a"))
    a("| Malformed CSV rows | %s |" % meta.get("malformed_rows", 0))
    a("| Unparseable timestamps | %d |" % result.unparsed_ts)
    a("")
    a("## Clock source")
    a("")
    a("Sources in log: %s" % (", ".join("%s=%d" % kv for kv in sorted(result.sources.items())) or "none"))
    a("")
    if result.source_none:
        a("**WARNING: %d records have source NONE (logger unsynced); their timestamps are not trustworthy.**"
          % result.source_none)
    else:
        a("Records with source NONE: 0")
    a("")
    a("## Timestamp difference (logger - PC), ms")
    a("")
    st = result.diff_stats
    if st:
        a("| n | min | max | mean | median | p95 | stddev |")
        a("|---|---|---|---|---|---|---|")
        a("| %d | %d | %d | %s | %s | %d | %s |" % (st["n"], st["min"], st["max"], _f(st["mean"]),
                                                  _f(st["median"]), st["p95"], _f(st["stddev"])))
    else:
        a("No matched keys, no statistics.")
    a("")
    a("Note: diff_ms includes the USB-serial latency and the logger loop latency, and is only meaningful "
      "when both clocks are NTP-synced. p95 is nearest-rank.")
    a("")
    if result.histogram:
        a("Histogram (5 ms buckets, non-empty only):")
        a("")
        a("| bucket (ms) | count |")
        a("|---|---|")
        for b in sorted(result.histogram):
            a("| [%d, %d) | %d |" % (b, b + 5, result.histogram[b]))
        a("")
        a("### 10 largest diffs (by absolute value)")
        a("")
        a("| key | logged seq | diff_ms |")
        a("|---|---|---|")
        for k, s, d in sorted(result.diffs, key=lambda t: -abs(t[2]))[:10]:
            a("| %s | %s | %d |" % (k, s, d))
        a("")
    a("## Missing keys")
    a("")
    if not result.missing:
        a("None.")
    else:
        for k in result.missing[:50]:
            a("- %s" % k)
        if len(result.missing) > 50:
            a("- ... and %d more (%d total)" % (len(result.missing) - 50, len(result.missing)))
    a("")
    a("## Unexpected keys")
    a("")
    a("\n".join("- %s" % k for k in result.unexpected[:50]) if result.unexpected else "None.")
    if len(result.unexpected) > 50:
        a("- ... and %d more (%d total)" % (len(result.unexpected) - 50, len(result.unexpected)))
    a("")
    a("## Duplicates")
    a("")
    a("\n".join("- %s x%d" % kv for kv in list(result.duplicates.items())[:50]) if result.duplicates else "None.")
    a("")
    return "\n".join(L)


def summary_line(result, meta):
    passed, why = evaluate(result, meta)
    return "%s: sent=%d logged=%d matched=%d missing=%d unexpected=%d dup=%d ooo=%d%s" % (
        "PASS" if passed else "FAIL", result.sent_total, result.logged_total, result.matched,
        len(result.missing), len(result.unexpected), len(result.duplicates), result.out_of_order,
        "" if passed else "  [" + "; ".join(why) + "]")


# ---------------------------------------------------------------- I/O helpers
def pc_ntp_state():
    try:
        out = subprocess.run(["timedatectl", "show", "-p", "NTPSynchronized", "--value"],
                             capture_output=True, text=True, timeout=3).stdout.strip()
        return out or "unknown"
    except Exception:
        return "unknown"


def make_run_dir(out_dir, run_id):
    path = os.path.join(out_dir, run_id)
    os.makedirs(out_dir, exist_ok=True)
    os.mkdir(path)  # FileExistsError if present: never overwrite
    return path


def read_text(path):
    with open(path, "r", encoding="utf-8", errors="replace", newline="") as f:
        return f.read()


def finish(run_dir, meta, sent_text, logged_text):
    sent_rows, bad1 = read_csv_rows(sent_text, ["key", "pc_utc"])
    logged_rows, bad2 = read_csv_rows(logged_text, ["key", "logger_utc"])
    meta["malformed_rows"] = bad1 + bad2
    res = compare(sent_rows, logged_rows)
    md = render_report(res, meta)
    with open(os.path.join(run_dir, "report.md"), "w") as f:
        f.write(md)
    print(summary_line(res, meta))
    print("report: %s" % os.path.join(run_dir, "report.md"))
    return 0 if evaluate(res, meta)[0] else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="logger serial port; use /dev/serial/by-id/... paths (not needed with --sd-file)")
    ap.add_argument("--count", type=int, default=500)
    ap.add_argument("--interval-ms", type=float, default=20)
    ap.add_argument("--key-bytes", type=int, default=8, help="random bytes per key (8 -> 16 hex chars)")
    ap.add_argument("--out-dir", default="test_runs")
    ap.add_argument("--keep-on-card", action="store_true", default=True,
                    help="keep the CSV on the card (default)")
    ap.add_argument("--rm-after", action="store_true", help="delete the card file after a verified fetch")
    ap.add_argument("--sd-file", metavar="PATH", help="offline: local logged CSV to compare (needs --sent)")
    ap.add_argument("--sent", metavar="PATH", help="offline: local sent CSV (with --sd-file)")
    ap.add_argument("--reset", action="store_true", help="reboot the logger before the run (default: no reset)")
    ap.add_argument("--verbose", action="store_true", help="print the logger's '# ' debug lines to stderr")
    a = ap.parse_args(argv)

    now = datetime.now(timezone.utc)
    run_id = now.strftime("%Y%m%d-%H%M%S")
    meta = {"run_id": run_id, "port": a.port, "count": a.count, "interval_ms": a.interval_ms,
            "key_bytes": a.key_bytes, "pc_ntp": pc_ntp_state(), "reset": "yes" if a.reset else "no", "start_utc": iso_utc_ms(now)}

    # ---- offline ----
    if a.sd_file:
        if not a.sent:
            print("--sd-file requires --sent", file=sys.stderr)
            return 2
        try:
            sent_text, logged_text = read_text(a.sent), read_text(a.sd_file)
            run_dir = make_run_dir(a.out_dir, run_id)
        except OSError as e:
            print("error: %s" % e, file=sys.stderr)
            return 2
        shutil.copyfile(a.sent, os.path.join(run_dir, "sent.csv"))
        shutil.copyfile(a.sd_file, os.path.join(run_dir, "logged.csv"))
        meta.update(port="offline", count=None, interval_ms=None, key_bytes=None, end_utc=meta["start_utc"])
        return finish(run_dir, meta, sent_text, logged_text)

    # ---- online ----
    if not a.port:
        print("--port is required (or use --sd-file with --sent)", file=sys.stderr)
        return 2
    if a.count < 1 or not (1 <= a.key_bytes <= 32) or a.interval_ms < 0:
        print("invalid --count/--key-bytes/--interval-ms", file=sys.stderr)
        return 2

    import serial
    from logger_link import LoggerError, LoggerLink

    def dbg(line):
        if a.verbose:
            print(line, file=sys.stderr)

    try:
        run_dir = make_run_dir(a.out_dir, run_id)
    except OSError as e:
        print("cannot create run dir: %s" % e, file=sys.stderr)
        return 2
    link = LoggerLink(a.port, debug_cb=dbg, reset=a.reset)
    try:
        link.open()
    except (serial.SerialException, OSError) as e:
        print("cannot open %s: %s" % (a.port, e), file=sys.stderr)
        return 2

    sent_path = os.path.join(run_dir, "sent.csv")
    logged_path = os.path.join(run_dir, "logged.csv")
    sent_n = 0
    try:
        with link:
            hello = link.handshake(60)
            print("fw=%s source=%s time=%s sd=%s bridge=%s" % tuple(
                hello.get(k, "?") for k in ("fw", "source", "time", "sd", "bridge")))
            meta["fw"], meta["source"] = hello.get("fw"), hello.get("source")
            if hello.get("sd") != "OK":
                print("ABORT: logger SD card is not OK", file=sys.stderr)
                return 2
            if hello.get("source") == "NONE":
                print("*** WARNING: logger clock source is NONE (unsynced): timestamps are NOT trustworthy ***",
                      file=sys.stderr)
            start = link.command("KT START " + run_id, timeout=10)
            path = parse_path(start)
            interrupted = False
            used = set()
            t0 = time.monotonic()
            with open(sent_path, "w", newline="") as sf:
                w = csv.writer(sf)
                w.writerow(SENT_COLS)
                try:
                    for i in range(1, a.count + 1):
                        key = secrets.token_hex(a.key_bytes)
                        while key in used:
                            key = secrets.token_hex(a.key_bytes)
                        used.add(key)
                        delay = t0 + i * a.interval_ms / 1000.0 - time.monotonic()
                        if delay > 0:
                            time.sleep(delay)
                        pc_utc = datetime.now(timezone.utc)
                        link.send_raw_line("K " + key)
                        w.writerow([i, key, iso_utc_ms(pc_utc)])
                        sf.flush()
                        sent_n = i
                        if i % 10 == 0 or i == a.count:
                            print("\rsent %d/%d" % (i, a.count), end="", file=sys.stderr, flush=True)
                except KeyboardInterrupt:
                    interrupted = True
                    print("\ninterrupted: stopping key test", file=sys.stderr)
            print(file=sys.stderr)
            meta["interrupted"] = "yes" if interrupted else "no"
            time.sleep(0.5)
            stop = link.command("KT STOP", timeout=15)
            kv = parse_kv_local(stop)
            meta["end_utc"] = iso_utc_ms(datetime.now(timezone.utc))
            meta["logger_count"] = int(kv.get("count", -1))
            meta["bad"] = int(kv.get("bad", -1))
            meta["rx_overflow"] = int(kv.get("rx_overflow", -1))
            path = kv.get("path", path)
            data = link.get(path)
            with open(logged_path, "wb") as f:
                f.write(data)
            rc = finish(run_dir, meta, read_text(sent_path), data.decode("utf-8", "replace"))
            if a.rm_after:
                try:
                    link.rm(path)
                    print("removed %s from the card" % path)
                except LoggerError as e:
                    print("warning: RM failed: %s" % e, file=sys.stderr)
            return rc
    except LoggerError as e:
        print("logger error: %s" % e, file=sys.stderr)
        return 2
    except (serial.SerialException, OSError) as e:
        print("serial error: %s" % e, file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        return 2


def parse_kv_local(line):
    from logger_link import parse_kv
    return parse_kv(line)


def parse_path(line):
    return parse_kv_local(line).get("path")


if __name__ == "__main__":
    sys.exit(main())
