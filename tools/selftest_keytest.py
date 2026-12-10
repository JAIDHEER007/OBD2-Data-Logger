#!/usr/bin/env python3
"""Offline self-test for keytest.py (pure compare/report logic + end-to-end against fake_logger).

Run:  python3 tools/selftest_keytest.py
Uses a temp dir under $XDG_RUNTIME_DIR (or the system temp dir) and deletes it afterwards.
No real serial port is opened.
"""
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import keytest  # noqa: E402
from fake_logger import FakeLogger  # noqa: E402


def mk(n, offset_ms=7, source="NTP"):
    sent = [{"seq": str(i), "key": "%016x" % i, "pc_utc": "2026-12-10T08:00:%02d.100Z" % (i % 60)}
            for i in range(1, n + 1)]
    logged = [{"seq": str(i), "key": "%016x" % i,
               "logger_utc": "2026-12-10T08:00:%02d.%03dZ" % (i % 60, 100 + offset_ms), "source": source}
              for i in range(1, n + 1)]
    return sent, logged


META = {"run_id": "t", "logger_count": None, "bad": None, "rx_overflow": None}


class TestCompare(unittest.TestCase):
    def test_clean(self):
        s, l = mk(20)
        r = keytest.compare(s, l)
        self.assertEqual((r.matched, r.missing, r.unexpected, r.duplicates, r.out_of_order), (20, [], [], {}, 0))
        self.assertEqual(r.diff_stats["min"], 7)
        self.assertEqual(r.diff_stats["p95"], 7)
        self.assertEqual(r.histogram, {5: 20})
        self.assertTrue(keytest.evaluate(r, META)[0])
        self.assertIn("PASS", keytest.render_report(r, META))

    def test_missing_extra_dup_unsynced(self):
        s, l = mk(10)
        del l[2:4]                                           # keys 3,4 missing
        l.append({"seq": "11", "key": "ff" * 8, "logger_utc": "2026-12-10T08:00:01.000Z", "source": "NONE"})
        l.append(dict(l[0], seq="12"))                       # duplicate of key 1
        r = keytest.compare(s, l)
        self.assertEqual(r.missing, ["%016x" % 3, "%016x" % 4])
        self.assertEqual(r.unexpected, ["ff" * 8])
        self.assertEqual(r.duplicates, {"%016x" % 1: 2})
        self.assertEqual(r.source_none, 1)
        ok, why = keytest.evaluate(r, META)
        self.assertFalse(ok)
        md = keytest.render_report(r, META)
        self.assertIn("FAIL", md)
        self.assertIn("%016x" % 3, md)
        self.assertIn("source NONE", md)

    def test_out_of_order_and_stats(self):
        s, l = mk(5)
        l[0], l[1] = l[1], l[0]
        l[0]["seq"], l[1]["seq"] = "1", "2"
        r = keytest.compare(s, l)
        self.assertEqual(r.out_of_order, 1)
        self.assertEqual(keytest.stats([1, 2, 3, 4])["median"], 2.5)

    def test_logger_counters_fail(self):
        s, l = mk(3)
        r = keytest.compare(s, l)
        self.assertFalse(keytest.evaluate(r, dict(META, bad=1))[0])
        self.assertFalse(keytest.evaluate(r, dict(META, logger_count=2))[0])
        self.assertTrue(keytest.evaluate(r, dict(META, logger_count=3, bad=0, rx_overflow=0))[0])


class TestOfflineAndE2E(unittest.TestCase):
    def setUp(self):
        base = os.environ.get("XDG_RUNTIME_DIR") or None
        self.tmp = tempfile.mkdtemp(prefix="keytest_selftest_", dir=base)

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def run_e2e(self, drop=()):
        fl = FakeLogger(drop=drop).start()
        try:
            rc = keytest.main(["--port", fl.path, "--count", "50", "--interval-ms", "2",
                               "--out-dir", self.tmp, "--rm-after"])
            files = dict(fl.files)
        finally:
            fl.stop()
        run = os.path.join(self.tmp, os.listdir(self.tmp)[0])
        return rc, run, files

    def test_e2e_pass(self):
        rc, run, files = self.run_e2e()
        self.assertEqual(rc, 0)
        self.assertEqual(sorted(os.listdir(run)), ["logged.csv", "report.md", "sent.csv"])
        self.assertEqual(files, {})                      # --rm-after removed it

    def test_e2e_drop_two(self):
        rc, run, _ = self.run_e2e(drop={10, 25})
        self.assertEqual(rc, 1)
        sent = open(os.path.join(run, "sent.csv")).read().splitlines()[1:]
        k10, k25 = sent[9].split(",")[1], sent[24].split(",")[1]
        md = open(os.path.join(run, "report.md")).read()
        self.assertIn(k10, md)
        self.assertIn(k25, md)
        self.assertIn("2 missing keys", md)

    def test_offline_mode(self):
        s, l = mk(5)
        sp, lp = os.path.join(self.tmp, "s.csv"), os.path.join(self.tmp, "l.csv")
        open(sp, "w").write("seq,key,pc_utc\n" + "".join("%s,%s,%s\n" % (r["seq"], r["key"], r["pc_utc"]) for r in s))
        open(lp, "w").write("seq,key,logger_utc,source\n" + "".join(
            "%s,%s,%s,%s\n" % (r["seq"], r["key"], r["logger_utc"], r["source"]) for r in l))
        out = os.path.join(self.tmp, "out")
        self.assertEqual(keytest.main(["--sd-file", lp, "--sent", sp, "--out-dir", out]), 0)


if __name__ == "__main__":
    unittest.main(verbosity=2)
