"""PC side of the PC<->logger console link (DS3231_rtc_uart/docs/PROTOCOL.md, section 2).

Module only, no CLI.

Reset behaviour (verified on the ONE+ with its CH340): the port is opened with DTR=True and
RTS=True. Opening with both False RESETS the ESP32, because pyserial updates DTR before RTS, so
RTS is briefly asserted alone and that pulls EN low. Both asserted = idle, no reset, and closing
does not reset either. LoggerLink(reset=True) performs a deliberate classic auto-reset after
opening (EN low = DTR False and RTS True) and returns to the idle state.
"""
import collections
import re
import time
import zlib

import serial


def reset_esp32(ser):
    """Classic auto-reset: EN low (DTR False, RTS True), release, then back to the idle state."""
    ser.dtr = False
    ser.rts = True
    time.sleep(0.1)
    ser.rts = False
    ser.dtr = False
    time.sleep(0.05)
    ser.dtr = True
    ser.rts = True


class LoggerError(Exception):
    """An ERR reply, a timeout, or a protocol/CRC violation."""


def parse_kv(line):
    """Return {key: value} for every `key=value` token in the line."""
    out = {}
    for tok in line.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            out[k] = v
    return out


class LoggerLink:
    def __init__(self, port, baud=115200, timeout=5.0, debug_cb=None, reset=False):
        self.port = port
        self.reset = reset
        self.baud = baud
        self.timeout = timeout
        self.debug_cb = debug_cb              # called with each '# ' line
        self.debug_lines = collections.deque(maxlen=500)
        self.status_lines = []                # every 'STATUS ' line seen
        self._ser = None
        self._buf = bytearray()

    # ---- lifecycle -------------------------------------------------
    def open(self):
        ser = serial.Serial()
        ser.port = self.port
        ser.baudrate = self.baud
        ser.dtr = True      # set before open(): both asserted = no reset (see module docstring)
        ser.rts = True
        ser.timeout = 0.05
        ser.write_timeout = 5
        ser.open()
        self._ser = ser
        if self.reset:
            reset_esp32(ser)
            ser.reset_input_buffer()
        return self

    def close(self):
        if self._ser is not None:
            try:
                self._ser.close()
            finally:
                self._ser = None

    def __enter__(self):
        if self._ser is None:
            self.open()
        return self

    def __exit__(self, *exc):
        self.close()
        return False

    # ---- low level -------------------------------------------------
    def _fill(self):
        data = self._ser.read(max(1, self._ser.in_waiting))
        if data:
            self._buf += data

    def flush_input(self):
        self._ser.reset_input_buffer()
        self._buf.clear()

    def readline(self, timeout=None):
        """Next non-debug line (may be ''), or None on timeout. '# ' lines go to debug_lines."""
        deadline = time.monotonic() + (self.timeout if timeout is None else timeout)
        while True:
            i = self._buf.find(b"\n")
            if i >= 0:
                raw = bytes(self._buf[:i + 1])
                del self._buf[:i + 1]
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                if line.startswith("# "):
                    self.debug_lines.append(line)
                    if self.debug_cb:
                        self.debug_cb(line)
                    continue
                if line.startswith("STATUS "):
                    self.status_lines.append(line)
                return line
            if time.monotonic() >= deadline:
                return None
            self._fill()

    def _read_exact(self, n, deadline):
        while len(self._buf) < n:
            if time.monotonic() >= deadline:
                raise LoggerError("timeout reading %d raw bytes (got %d)" % (n, len(self._buf)))
            self._fill()
        data = bytes(self._buf[:n])
        del self._buf[:n]
        return data

    def send_raw_line(self, s):
        """Write s + '\\n'; no reply is expected (K lines)."""
        self._ser.write((s + "\n").encode("ascii"))

    def _expect(self, word, timeout):
        """Wait for 'OK <word>' / 'ERR <word> ...'; other lines are ignored."""
        deadline = time.monotonic() + timeout
        ok, err = "OK " + word, "ERR " + word
        while True:
            line = self.readline(max(0.0, deadline - time.monotonic()))
            if line is None:
                raise LoggerError("timeout waiting for reply to %s" % word)
            if line == ok or line.startswith(ok + " "):
                return line
            if line == err or line.startswith(err + " "):
                raise LoggerError(line)

    # ---- commands --------------------------------------------------
    def command(self, line, timeout=5):
        """Send a command, return its OK reply line. Raises LoggerError on ERR or timeout."""
        word = line.split()[0]
        self.send_raw_line(line)
        return self._expect(word, timeout)

    def handshake(self, total_timeout=60):
        """Send HELLO every 2 s until 'OK HELLO'. Returns the parsed key=value dict."""
        self.flush_input()
        deadline = time.monotonic() + total_timeout
        while time.monotonic() < deadline:
            self.send_raw_line("HELLO")
            until = min(deadline, time.monotonic() + 2.0)
            while True:
                line = self.readline(max(0.0, until - time.monotonic()))
                if line is None:
                    break
                if line.startswith("OK HELLO"):
                    # swallow replies to earlier HELLOs
                    while self.readline(0.15) is not None:
                        pass
                    return parse_kv(line)
        raise LoggerError("no OK HELLO within %ss" % total_timeout)

    def ls(self, dir="/"):
        """Return [(type, path, size)]; size is None for directories."""
        self.send_raw_line("LS " + dir)
        self._expect("LS", self.timeout)
        entries = []
        while True:
            line = self.readline(self.timeout)
            if line is None:
                raise LoggerError("timeout during LS")
            if line == "":
                continue
            if line.startswith("END LS"):
                n = int(parse_kv(line).get("count", -1))
                if n != len(entries):
                    raise LoggerError("LS count mismatch: END says %d, got %d" % (n, len(entries)))
                return entries
            if line.startswith("ERR LS"):
                raise LoggerError(line)
            if line.startswith("F "):
                path, size = line[2:].rsplit(" ", 1)
                entries.append(("F", path, int(size)))
            elif line.startswith("D "):
                entries.append(("D", line[2:], None))
            else:
                raise LoggerError("unexpected LS line: %r" % line)

    def get(self, path):
        """Fetch a file as bytes, verifying size and CRC-32."""
        self.send_raw_line("GET " + path)
        reply = self._expect("GET", self.timeout)
        m = re.search(r"\bsize=(\d+)\s*$", reply)
        if not m:
            raise LoggerError("bad GET reply: %r" % reply)
        n = int(m.group(1))
        data = self._read_exact(n, time.monotonic() + max(10.0, 10.0 + n / 5000.0))
        end = None
        deadline = time.monotonic() + 10.0
        skipped_empty = False
        while True:
            line = self.readline(max(0.0, deadline - time.monotonic()))
            if line is None:
                raise LoggerError("timeout waiting for END GET")
            if line == "" and not skipped_empty:
                skipped_empty = True
                continue
            end = line
            break
        if not end.startswith("END GET"):
            raise LoggerError("expected END GET, got %r" % end)
        want = parse_kv(end).get("crc32")
        got = "%08X" % (zlib.crc32(data) & 0xFFFFFFFF)
        if want is None or want.upper() != got:
            raise LoggerError("CRC mismatch for %s: logger=%s pc=%s" % (path, want, got))
        return data

    def rm(self, path):
        return self.command("RM " + path)

    def df(self):
        return parse_kv(self.command("DF"))
