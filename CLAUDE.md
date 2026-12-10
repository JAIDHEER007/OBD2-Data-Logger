# OBD2 Data Logger: Freematics ONE+ Model A + ESP32-C3 RTC bridge

Custom firmware for a Freematics ONE+ **Model A** (ESP32, 16 MB flash, microSD over SPI, OBD-II).
A 32 GB microSD card is fitted. An **ESP32-C3 SuperMini** with a **DS3231 RTC** hangs off the
ONE+ 4-pin Molex I/O connector. It talks to the logger over UART and is powered from that connector.
Arduino framework, built with PlatformIO. Two separate firmwares, each flashed over its own USB cable.

Stage 1 (current): a test firmware. No OBD yet.
1. The logger connects to WiFi (`include/secrets.h`), gets UTC from NTP, and also reads the DS3231 time from the bridge over UART.
2. It sets the ESP32 system clock (`settimeofday`), using NTP first and the DS3231 as fallback. After a good NTP sync it tells the bridge to rewrite the DS3231.
3. **Key test mode**: the PC sends unique random keys over USB serial. The logger writes each key with its UTC timestamp to the SD card. The PC keeps its own `key + UTC send time` log.
4. After the run, the PC tool compares the two logs. It reports missing, duplicate and unexpected keys, plus timestamp-difference statistics.

## Layout
Each development stage lives in its own top-level **stage folder**. When a stage is done, it is committed and git-tagged. The current stage is `DS3231_rtc_uart/` (RTC bridge + UART + NTP + SD key test). Inside a stage, each firmware is its own PlatformIO project; build it with `pio run -d <stage>/<project>`. PC tools in `tools/` are shared across stages. The logger's **SD file service** (`LS`/`GET`/`RM`/`DF` over USB serial, see `DS3231_rtc_uart/docs/PROTOCOL.md`) is permanent: every future logger firmware keeps it, because the SD card is never taken out of the logger.

- `DS3231_rtc_uart/logger/`: firmware for the Freematics ONE+ Model A (ESP32)
  - `platformio.ini`: env `freematics`, `platform = espressif32`, `board = esp-wrover-kit` (the same as Freematics `firmware_v5`), `board_build.partitions = huge_app.csv`, `monitor_speed = 115200`
  - `src/main.cpp`, `include/secrets.h` (git-ignored) plus `include/secrets.example.h` (committed template)
  - `logs/BUILD_LOG.md`, written by build-logger
- `DS3231_rtc_uart/rtc_bridge/`: firmware for the ESP32-C3 SuperMini with the DS3231
  - `platformio.ini`: env `supermini`, `board = esp32-c3-devkitm-1`, `build_flags = -DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=1` (USB CDC is the debug console), lib `adafruit/RTClib`
  - `src/main.cpp`, `logs/BUILD_LOG.md`
- `DS3231_rtc_uart/common/include/timelink_protocol.h`: the UART protocol between logger and bridge (commands, framing, field formats). It is shared by both projects through `build_flags = -I../common/include`. **Single source of truth**: change it, and you must rebuild both firmwares.
- `DS3231_rtc_uart/docs/`: `PROTOCOL.md` (UART protocol and the PC↔logger key-test protocol), `WIRING.md`, `wiring.svg`, `SD_FORMAT.md` (file names and CSV columns on the card)
- `tools/`: PC-side Python (pyserial 3.5 is installed system-wide)
  - `logger_link.py`: shared module: open the logger port without resetting it, the handshake, commands, and the binary-safe `GET` file transfer
  - `sdfiles.py`: CLI for the logger SD card (`ls`, `get`, `rm`, `df`)
  - `keytest.py`: runs the key test (generate keys, send, log locally, fetch the SD log from the logger, compare, write the report)
  - `serial_capture.py`: non-interactive serial capture with a timeout, for agents (`pio device monitor` needs an interactive terminal)
- `test_runs/<YYYYmmdd-HHMMSS>/`: per-run output: `sent.csv`, `logged.csv`, `report.md`. Raw CSVs are git-ignored; `report.md` is committed only when asked.
- `third_party/Freematics/`: a clone of github.com/stanleyhuangyc/Freematics for the `FreematicsPlus` library (git-ignored, pinned commit recorded here once cloned). Stage 1 doesn't need it: WiFi, SD, UART and time are Arduino-ESP32 core. It is added through `lib_extra_dirs` when OBD work starts.

## Hardware (fixed facts, don't change)

### Freematics ONE+ Model A (logger)
- microSD: SPI, **CS = GPIO5**, default VSPI pins (SCK 18, MISO 19, MOSI 23). The card is 32 GB, which is the board's stated maximum. It must be **FAT32**. Use the Arduino `SD` library.
- Molex 4-pin I/O → bridge UART: **logger RX = GPIO34** (input-only pin), **logger TX = GPIO26**. Use a hardware UART (`Serial1`/`HardwareSerial(1)`) with those pins remapped. FreematicsPlus calls these `PIN_MOLEX_2`/`PIN_MOLEX_4`.
- Molex **VCC (5 V) is switched by GPIO12**. The logger must drive GPIO12 HIGH to power the bridge, and then wait for the bridge to boot (about 1 s) before talking to it. GPIO12 is an ESP32 strapping pin (MTDI). Only configure it after boot, never with an external pull-up.
- Don't use the Freematics reserved pins for anything else: 2, 4 (LED), 13/14 (co-processor link), 15, 25 (buzzer), 27, 32, 33, 35.
- USB console: 115200 baud. The key test runs over this port.

### ESP32-C3 SuperMini (rtc_bridge), wiring as built
| Molex pin | Freematics signal | Dupont colour | SuperMini pin |
|---|---|---|---|
| 1 | GND | Black | G |
| 2 | GPIO26 (logger TX) | **White** | GPIO3 (bridge UART RX) |
| 3 | VCC 5 V (switched by GPIO12) | Red | 5V |
| 4 | GPIO34 (logger RX) | **Green** | GPIO4 (bridge UART TX) |

On this cable, **white carries GPIO26 (logger TX) and green carries GPIO34 (logger RX)**. That's the opposite of the Freematics colour code; it was verified on hardware on 2026-12-10, where the documented colours left TX facing TX. The GPIO numbers on the logger side (RX 34, TX 26, power 12) are confirmed. Freematics' alternative map (32/33/15, for co-processor devtype 1..13) does not apply: this board's co-processor gives no `ATI` reply.

| SuperMini pin | DS3231 pin |
|---|---|
| 3.3 | VCC |
| G | GND |
| GPIO6 | SDA |
| GPIO7 | SCL |
| (none) | SQW and 32K left unconnected |

- Bridge UART: `HardwareSerial(1)` with RX = 3 and TX = 4. USB CDC (`Serial`) is the bridge's debug console only.
- The DS3231 always holds **UTC**. Never store local time in it. It has a CR2032 coin cell, and the module's charge diode has been removed (correct for a non-rechargeable cell).
- Roles: the **logger** owns WiFi, NTP and the decision to set the DS3231. The **bridge** is only a UART↔I2C bridge for the DS3231 (no WiFi, no time logic). Only the logger sends `$SET` in normal use. The bridge USB console exists for bench tests.
- Keep GPIO8 (onboard LED, strapping) and GPIO9 (BOOT button, strapping) free of external wiring.

### Power and flashing
- **Flash each board separately over its own USB cable.** Don't plug the SuperMini's USB in while it is powered from the Molex 5 V. Its 5V pin may feed straight into USB VBUS, which would back-feed the PC or the logger. To flash the bridge, unplug the Molex cable first (or confirm a diode on the SuperMini 5V line and record that here).
- **Opening the ONE+ port resets the ESP32** if DTR/RTS are toggled (CH340 auto-reset circuit). PC tools open it with **DTR and RTS both asserted** (the two transistors cancel, so there is no reset, and closing doesn't reset it either; verified 2026-12-10). Use `--reset` only when a reboot is wanted.
- Serial ports: the SuperMini enumerates as `/dev/ttyACM*` (native USB, Espressif VID 303a). The ONE+ enumerates as `/dev/ttyUSB*` (USB-UART bridge). Always pick the port through `/dev/serial/by-id/...`. Never upload to an unverified port. Seen on 2026-12-10:
  - ONE+ (logger), CH340: `/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` (→ ttyUSB0). The CH340 has no serial number, so with any other CH340 device plugged in this ID is ambiguous: stop and ask.
  - SuperMini (bridge): `/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_44:B1:76:01:EA:B8-if00` (→ ttyACM0)
- If an upload to the C3 fails to connect: hold BOOT, tap RESET, release BOOT, then retry.

## Time and data rules
- Every timestamp on the card, on the wire and in PC logs is **UTC ISO-8601 with milliseconds**: `2026-12-10T08:15:30.123Z`. No local time anywhere.
- Time source priority: NTP (WiFi), then DS3231 via the bridge, then "unsynced". An unsynced clock must be flagged in every record and on serial. Never write a fake timestamp.
- SD writes must survive power loss. Append to the file, flush at a bounded interval (≤ 50 ms in key-test mode; records are timestamped and queued in RAM before any SD work), and never keep a file open across mode changes.
- WiFi credentials live only in `DS3231_rtc_uart/logger/include/secrets.h` (git-ignored). Never print, log or commit them.

## Tooling
- PlatformIO CLI: `~/.platformio/penv/bin/pio` (6.2.0, in a venv. pipx isn't installed and system pip is PEP 668-locked). `espressif32` 9.0.0 is installed (Arduino-ESP32 core 4.0.0, GCC 15.2). Both projects pin `platform = espressif32@9.0.0`. FreematicsPlus (written for core 2.x) may need porting when OBD work starts.
- Build: `pio run -d <project>` · Upload: `pio run -d <project> -t upload --upload-port /dev/serial/by-id/<id>` · Monitor: `pio device monitor -p <port> -b 115200` (interactive; the user runs it)
- The user is in the `dialout` group.
- SVG render check: `~/.local/share/svg-render/venv/bin/python ~/coding/MAX7219_clock/tools/render_svg.py <file.svg>` (or copy that script into `tools/` when first needed)

## Workflow: the main session (Opus) orchestrates, agents do the work
The main session plans, writes precise specs (including protocol changes in `DS3231_rtc_uart/common/` and `DS3231_rtc_uart/docs/PROTOCOL.md`), reviews diffs, makes hardware decisions and checks hardware results. Agents are defined in `.claude/agents/`:
- **firmware-coder** (Sonnet): writes and changes firmware in `DS3231_rtc_uart/logger/`, `DS3231_rtc_uart/rtc_bridge/` and `DS3231_rtc_uart/common/` from a spec, then builds to verify. It never uploads.
- **pc-tool-writer** (Sonnet): writes the PC Python tools in `tools/` (key test, serial capture, compare and report), with offline self-tests.
- **hw-test-runner** (Haiku): runs `tools/` scripts against the connected boards (key test, serial capture) and summarizes results into `test_runs/`. It never flashes or edits code.
- **build-logger** (Haiku): builds and uploads (to a verified port only), then appends to `<project>/logs/BUILD_LOG.md`.
- **toolchain-installer** (Haiku): installs and repairs PlatformIO, `espressif32`, libraries and the Freematics clone.
- **doc-writer** (Haiku): Markdown docs (WIRING.md, PROTOCOL.md, SD_FORMAT.md, READMEs).
- **svg-reviewer** (Haiku): renders and checks wiring SVGs. It doesn't edit.
- **git-committer** (Haiku): git init, `.gitignore`, staging and commits. It never pushes unless asked.

Typical feature loop: spec → firmware-coder and/or pc-tool-writer → orchestrator reviews the diff → build-logger uploads (one board at a time) → hw-test-runner runs the test → orchestrator reviews the report → doc-writer → git-committer (when asked).
The orchestrator only makes small direct edits itself (one-line fixes or doc corrections) when delegating would cost more than it saves.
