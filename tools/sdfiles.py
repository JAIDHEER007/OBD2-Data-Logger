#!/usr/bin/env python3
"""CLI for the logger's SD file service and console commands.

Example:
  sdfiles.py --port /dev/serial/by-id/usb-...-port0 ls /keytest
  sdfiles.py --port ... get /keytest/20261210-082000.csv -o run.csv
Exit codes: 0 ok, 1 logger error, 2 usage/connection error.
"""
import argparse
import os
import sys

import serial

from logger_link import LoggerError, LoggerLink


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True, help="serial port; use /dev/serial/by-id/... paths")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--hello-timeout", type=float, default=60, help="handshake timeout in s (default 60)")
    ap.add_argument("--reset", action="store_true", help="reset the logger after opening (default: no reset)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("ls", help="list a directory"); p.add_argument("dir", nargs="?", default="/")
    p = sub.add_parser("get", help="download a file")
    p.add_argument("remote"); p.add_argument("-o", "--output")
    p.add_argument("--force", action="store_true", help="overwrite an existing local file")
    p = sub.add_parser("rm", help="delete a file"); p.add_argument("remote")
    sub.add_parser("df", help="SD card usage")
    sub.add_parser("hello", help="handshake info")
    sub.add_parser("time", help="logger time and source")
    sub.add_parser("rtc", help="fresh DS3231 read")
    sub.add_parser("sync", help="re-run NTP and set the RTC")
    a = ap.parse_args(argv)

    local = None
    if a.cmd == "get":
        local = a.output or os.path.basename(a.remote.rstrip("/"))
        if os.path.exists(local) and not a.force:
            print("refusing to overwrite %s (use --force)" % local, file=sys.stderr)
            return 2
    try:
        link = LoggerLink(a.port, a.baud, reset=a.reset)
        link.open()
    except (serial.SerialException, OSError) as e:
        print("cannot open %s: %s" % (a.port, e), file=sys.stderr)
        return 2
    try:
        with link:
            hello = link.handshake(a.hello_timeout)
            if a.cmd == "hello":
                for k, v in hello.items():
                    print("%-8s %s" % (k, v))
            elif a.cmd == "ls":
                for typ, path, size in link.ls(a.dir):
                    print("%s %10s  %s" % (typ, "" if size is None else size, path))
            elif a.cmd == "get":
                data = link.get(a.remote)
                with open(local, "wb") as f:
                    f.write(data)
                print("%s -> %s (%d bytes, CRC ok)" % (a.remote, local, len(data)))
            elif a.cmd == "rm":
                print(link.rm(a.remote))
            elif a.cmd == "df":
                for k, v in link.df().items():
                    print("%-9s %s" % (k, v))
            elif a.cmd == "time":
                print(link.command("TIME"))
            elif a.cmd == "rtc":
                print(link.command("RTC", timeout=5))
            elif a.cmd == "sync":
                print(link.command("SYNC", timeout=40))
    except LoggerError as e:
        print("logger error: %s" % e, file=sys.stderr)
        return 1
    except (serial.SerialException, OSError) as e:
        print("serial error: %s" % e, file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
