
## 2026-12-10 11:14 · build + upload (freematics)

- **Build** `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/logger` at 2026-12-10 11:14:00 · **SUCCESS** in 14 s
  - RAM:   28.2% (used 92532 bytes from 327680 bytes)
  - Flash: 32.4% (used 1018099 bytes from 3145728 bytes)
- **Upload** `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/logger -t upload --upload-port /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` at 2026-12-10 11:14:17 (port resolves to /dev/ttyUSB0) · **SUCCESS** in 21 s
  - Hash of data verified.
- Molex cable disconnected during flash, per user. Only the ONE+ was flashed.

## 2026-12-10 11:22 · build + upload (freematics, v1.0.1 with diagnostics)

- **Build** `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/logger` at 2026-12-10 11:22:02 · **SUCCESS** in 1.0 s (incremental)
  - RAM:   28.3% (used 92596 bytes from 327680 bytes)
  - Flash: 32.9% (used 1036271 bytes from 3145728 bytes)
- **Upload** `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/logger -t upload --upload-port /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` at 2026-12-10 11:22:07 (port resolves to /dev/ttyUSB0) · **SUCCESS** in 21.3 s
  - Hash of data verified. Hard reset via RTS.
- SuperMini was not on USB (powered from Molex, as expected). Only the ONE+ was flashed.

## 2026-12-10 18:52 · build + upload (freematics, v1.1.0)

- Build `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/logger` and upload in one run: **SUCCESS** (build plus upload 21.2 s)
  - RAM:   [===       ]  28.7% (used 94028 bytes from 327680 bytes)
  - Flash: [===       ]  33.0% (used 1038011 bytes from 3145728 bytes)
- Upload `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/logger -t upload --upload-port /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` (resolves to /dev/ttyUSB0): **SUCCESS**, hard reset via RTS
- The SuperMini was not flashed in this run. Only the ONE+ was flashed.

## 2026-12-10 18:55:03
- Command: `pio run -d logger -t upload --upload-port /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` (by orchestrator)
- SUCCESS. v1.1.0 + fix: failed bridge detection restores the primary pin map (hot-plug listened on 32/33)

## 2026-12-10 19:07:21
- Command: `pio run -d logger -t upload --upload-port /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` (by orchestrator)
- SUCCESS. v1.2.0: power-gated bridge probing with soft start

## 2026-12-10 19:18:38
- Command: `pio run -d logger -t upload --upload-port /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` (by orchestrator)
- SUCCESS. v1.3.0: multi-sample NTP client
