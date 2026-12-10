#!/usr/bin/env python3
"""Non-interactive serial capture with a hard time limit (for agents).

Opens the port with DTR and RTS both asserted (no ESP32 reset; both False would reset it)
unless --reset is given.
Example:
  serial_capture.py --port /dev/serial/by-id/usb-...-if00-port0 --seconds 10 --send HELLO
"""
import argparse
import sys
import time

import serial

from logger_link import reset_esp32


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True, help="serial port; use /dev/serial/by-id/... paths")
    ap.add_argument("--seconds", type=float, required=True, help="capture duration")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--send", action="append", default=[], metavar="LINE",
                    help="line to send after --send-delay (repeatable)")
    ap.add_argument("--send-delay", type=float, default=1.0, help="seconds before sending (default 1)")
    ap.add_argument("--reset", action="store_true",
                    help="reset the ESP32 after opening (default: no reset)")
    ap.add_argument("--out", help="also write the timestamped lines to this file")
    a = ap.parse_args(argv)

    ser = serial.Serial()
    ser.port, ser.baudrate = a.port, a.baud
    ser.dtr = True
    ser.rts = True
    ser.timeout = 0.1
    try:
        ser.open()
    except (serial.SerialException, OSError) as e:
        print("cannot open %s: %s" % (a.port, e), file=sys.stderr)
        return 2
    out = open(a.out, "w") if a.out else None
    t0 = time.monotonic()

    def emit(text):
        line = "[%8.3f] %s" % (time.monotonic() - t0, text)
        print(line, flush=True)
        if out:
            out.write(line + "\n")
            out.flush()

    buf = bytearray()
    try:
        if a.reset:
            reset_esp32(ser)
            t0 = time.monotonic()
        sent = False
        while time.monotonic() - t0 < a.seconds:
            if not sent and a.send and time.monotonic() - t0 >= a.send_delay:
                for s in a.send:
                    ser.write((s + "\n").encode())
                    emit(">> " + s)
                    time.sleep(0.1)
                sent = True
            buf += ser.read(max(1, ser.in_waiting))
            while b"\n" in buf:
                i = buf.index(b"\n")
                raw = bytes(buf[:i])
                del buf[:i + 1]
                emit(raw.decode("utf-8", "replace").rstrip("\r"))
        if buf:
            emit(bytes(buf).decode("utf-8", "replace").rstrip("\r") + " (no newline)")
    except KeyboardInterrupt:
        pass
    finally:
        ser.close()
        if out:
            out.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
