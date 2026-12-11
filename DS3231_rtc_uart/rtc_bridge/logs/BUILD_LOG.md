
## 2026-12-10 11:07 - build + upload (supermini)

- Build command: `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/rtc_bridge` - SUCCESS (about 1 s, incremental)
  - RAM:   [          ]   4.8% (used 15820 bytes from 327680 bytes)
  - Flash: [===       ]  25.3% (used 332053 bytes from 1310720 bytes)
- Upload command: `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/rtc_bridge -t upload --upload-port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_44:B1:76:01:EA:B8-if00` (resolves to /dev/ttyACM0)
- Upload result: FAILED after 6 s
  - Error: `A fatal error occurred: Failed to start stub flasher. There was no response.` (after "Connected to ESP32-C3")
  - Likely cause: the chip connected but did not answer the stub loader; try the manual boot-mode step (hold BOOT, tap RESET, release BOOT) and retry. Not retried automatically.

## 2026-12-10 11:08 upload retry (after manual download mode)
- Attempt 2 (first retry of this session, with stub): `pio run -d DS3231_rtc_uart/rtc_bridge -t upload --upload-port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_44:B1:76:01:EA:B8-if00` (ttyACM0), FAILED after 51 s
  - Error: `A fatal error occurred: Failed to start stub flasher. There was no response.`
  - Likely cause: stub loader did not start on the C3 after the manual boot-mode entry.
- Attempt 3 (single retry with `PLATFORMIO_UPLOAD_FLAGS="--no-stub"`, same port): SUCCESS after 13 s (flash written, hash verified, hard reset via RTS)
  - RAM:   [          ]   4.8% (used 15820 bytes from 327680 bytes)
  - Flash: [===       ]  25.3% (used 332053 bytes from 1310720 bytes)
  - Note: the board was hard-reset by the uploader; the user should still confirm the new firmware is running (tap RESET if no output).

## 2026-12-10 11:45:16 - build + upload v1.0.1 heartbeat (supermini)

- Build command: `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/rtc_bridge` - SUCCESS (about 1 s)
  - RAM:   [          ]   4.8% (used 15844 bytes from 327680 bytes)
  - Flash: [===       ]  25.4% (used 332567 bytes from 1310720 bytes)
- Upload command: `pio run -d DS3231_rtc_uart/rtc_bridge -t upload --upload-port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_44:B1:76:01:EA:B8-if00` (resolves to /dev/ttyACM0; `upload_flags = --no-stub` from platformio.ini)
- Upload result: SUCCESS after 7.35 s (single attempt, connected, hash verified, hard reset via RTS)
- Molex cable was unplugged per user; ONE+ (ttyUSB0) not touched.

## 2026-12-10 18:52 · build + upload (supermini, v1.1.0)

- Build `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/rtc_bridge` and upload in one run: **SUCCESS** (build plus upload 7.4 s)
  - RAM:   [          ]   4.8% (used 15852 bytes from 327680 bytes)
  - Flash: [===       ]  25.4% (used 332661 bytes from 1310720 bytes)
- Upload `~/.platformio/penv/bin/pio run -d DS3231_rtc_uart/rtc_bridge -t upload --upload-port /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_44:B1:76:01:EA:B8-if00` (resolves to /dev/ttyACM0), single attempt, `--no-stub` from platformio.ini: **SUCCESS**
- Molex cable was reported unplugged by the user. Logger (ttyUSB0) was not touched by this run.
