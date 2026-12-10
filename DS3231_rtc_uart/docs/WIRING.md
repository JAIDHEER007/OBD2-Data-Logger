# Wiring: Freematics ONE+ Model A, ESP32-C3 SuperMini and DS3231

![Wiring](wiring.svg)

Diagram: [wiring.svg](wiring.svg). Related docs: [PROTOCOL.md](PROTOCOL.md) (the UART time link and the PC console link), [SD_FORMAT.md](SD_FORMAT.md) (files and CSV columns on the microSD card).

---

## 1. Overview

The stage 1 test setup has three boards:

| Board | Role |
|---|---|
| Freematics ONE+ Model A (ESP32, microSD, OBD-II) | The logger. It connects to WiFi, gets UTC from NTP, runs the key test and keeps the SD card. It has no RTC of its own. |
| ESP32-C3 SuperMini | The **RTC bridge**. It talks to the logger over a UART on the ONE+ Molex I/O connector and reads or writes the DS3231 over I2C. |
| DS3231 RTC module | The real-time clock. It always holds **UTC**, so the logger has a time source when NTP is not available. |

What connects to what, and why:

- **Time link (UART, 115200 8N1, 3.3 V logic)**: the ONE+ Molex pins 2 and 4 are the logger's TX and RX. They cross over to the SuperMini's RX and TX. The protocol is described in [PROTOCOL.md section 1](PROTOCOL.md#1-time-link-logger--bridge).
- **Power**: the ONE+ Molex pin 3 supplies 5 V to the SuperMini. The logger switches it with GPIO12. The logger drives GPIO12 HIGH, waits for the bridge to boot and then starts talking to it.
- **Ground**: the Molex GND (pin 1) is the common ground for the bridge.
- **RTC link (I2C)**: the SuperMini drives the DS3231 on GPIO6 (SDA) and GPIO7 (SCL) and powers it from its 3.3 V pin.
- **USB**: each board has its own USB port. Use them to flash each board separately and for debug output. See [section 6](#6-flashing).

---

## 2. Molex to SuperMini (time link and power)

Wire colours are those of the Dupont cables as built. They match the diagram.

| Molex pin | Freematics signal | Dupont colour | SuperMini pin |
|---|---|---|---|
| 1 | GND | Black | G |
| 2 | GPIO26 (logger TX) | White | GPIO3 (bridge UART RX) |
| 3 | VCC 5 V (switched by GPIO12) | Red | 5V |
| 4 | GPIO34 (logger RX) | Green | GPIO4 (bridge UART TX) |

> **Note:** This cable's colours differ from the Freematics colour code (verified 2026-12-10: the documented colours put TX on TX). Go by the GPIO, not the colour.

Direction of the two data wires:

- White: logger TX (GPIO26) to bridge RX (GPIO3).
- Green: bridge TX (GPIO4) to logger RX (GPIO34).

---

## 3. SuperMini to DS3231 (RTC link)

| SuperMini pin | DS3231 pin |
|---|---|
| 3.3 | VCC |
| G | GND |
| GPIO6 | SDA |
| GPIO7 | SCL |
| (none) | SQW and 32K left unconnected |

Suggested colours for these wires (the diagram uses them): orange 3.3 V, black GND, blue SDA, purple SCL.

---

## 4. Pin notes

| Pin | Note |
|---|---|
| ONE+ GPIO34 (logger RX) | Input-only pin. It can receive the bridge TX line but it cannot drive an output. |
| ONE+ GPIO26 (logger TX) | Output to the bridge RX (SuperMini GPIO3). |
| ONE+ GPIO12 | Switches the Molex 5 V (pin 3). It is also an ESP32 strapping pin (MTDI). Only configure it after boot. Never add an external pull-up to it. |
| ONE+ reserved pins | Do not use 2, 4 (LED), 13/14 (co-processor link), 15, 25 (buzzer), 27, 32, 33 or 35 for anything else. |
| SuperMini GPIO8 | Onboard LED and a strapping pin. Keep it free of external wiring. |
| SuperMini GPIO9 | BOOT button and a strapping pin. Keep it free of external wiring. |
| SuperMini GPIO3 / GPIO4 | Bridge UART RX and TX (`HardwareSerial(1)`). |
| SuperMini GPIO6 / GPIO7 | DS3231 SDA and SCL. |
| DS3231 supply | 3.3 V only (the SuperMini 3.3 pin). |
| DS3231 time base | It always holds **UTC**. Never store local time in it. |
| DS3231 backup battery | Its coin-cell backup keeps the clock running while the module has no power. |
| DS3231 OSF flag | The oscillator-stop flag. It is set when the clock lost power with no battery, or was never set. When OSF is set, the time is not trustworthy and the logger must not use it. See [PROTOCOL.md](PROTOCOL.md#commands-the-logger-is-the-master-the-bridge-only-replies) for the `$TIME` status field. |
| DS3231 SQW and 32K | Not connected. |

---

## 5. Power

- The 5 V on Molex pin 3 is **off** until the logger drives GPIO12 HIGH. With GPIO12 low, the SuperMini has no power from the Molex cable.
- After GPIO12 goes HIGH, the logger waits about 1 s for the bridge to boot, then sends `$PING` (see [PROTOCOL.md](PROTOCOL.md#timeouts-and-retries-logger-side)).
- The SuperMini 5V pin may be wired straight to its USB VBUS. If the SuperMini USB cable is plugged in while the Molex 5 V is on, the 5 V can flow back into the PC or into the logger through USB.

> **Warning: do not connect the SuperMini USB while the Molex cable powers it.** That is a 5 V back-feed. Unplug the Molex cable before you connect the SuperMini's USB. Only a diode on the SuperMini 5V line that has been confirmed and recorded in the project would change this. Until then, treat the risk as present.

---

## 6. Flashing

> **Flash each board separately, over its own USB cable.**

- **ONE+ (logger)**: connect only its USB cable, then flash it. The ONE+ enumerates as `/dev/ttyUSB*` (USB-UART bridge).
- **SuperMini (bridge)**: unplug the Molex cable first, then connect the SuperMini's USB. It enumerates as `/dev/ttyACM*` (native USB, Espressif VID 303a).
- With the Molex cable disconnected, both boards can sit on USB at once. Do not connect the SuperMini USB while the Molex cable is connected and powered.
- Always choose the port through `/dev/serial/by-id/...`. Never upload to a port you have not verified.

| Board | Port pattern | `/dev/serial/by-id` path (seen 2026-12-10) |
|---|---|---|
| ONE+ (logger), CH340 | `/dev/ttyUSB*` | `/dev/serial/by-id/usb-1a86_USB_Serial-if00-port0` (→ ttyUSB0) |
| SuperMini (bridge) | `/dev/ttyACM*` | `/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_44:B1:76:01:EA:B8-if00` (→ ttyACM0) |

The CH340 on the ONE+ has no serial number. If another CH340 device is plugged in, this ID is ambiguous: stop and ask before you upload.

**PC tools and the ONE+ port.** `tools/logger_link.py` and `tools/serial_capture.py` open the ONE+ port with DTR and RTS both asserted. With both asserted there is no reset, and closing the port does not reset it either. Opening with the lines de-asserted, or toggling them, resets the ESP32 through the CH340 auto-reset circuit. Use `--reset` (on `tools/keytest.py`, `tools/sdfiles.py` or `tools/serial_capture.py`) only when a reboot is wanted.

Upload command pattern, with `<project>` set to the firmware folder (`logger` or `rtc_bridge`) and `<id>` set to the verified `by-id` name. Run it for one board at a time, with only that board's USB connected (see [CLAUDE.md](../../CLAUDE.md)):

```
pio run -d <project> -t upload --upload-port /dev/serial/by-id/<id>
```

**SuperMini upload flags.** `DS3231_rtc_uart/rtc_bridge/platformio.ini` sets `upload_flags = --no-stub`, because the stub flasher times out over the C3's native USB. Keep that line. The upload may still fail to connect (see the recovery steps below). After a successful upload, press RESET once so the bridge runs the new firmware. Its USB console then prints `# boot rtc_bridge`.

**Boot-mode recovery for the SuperMini.** If an upload to the C3 fails to connect:

1. Hold the BOOT button (GPIO9).
2. Tap RESET.
3. Release BOOT.
4. Retry the upload.

---

## 7. SD card

- Card: 32 GB microSD, the board maximum. Format it as **FAT32**.
- It is on SPI with **CS = GPIO5** (default VSPI pins: SCK 18, MISO 19, MOSI 23).
- The card stays in the logger. You read it over USB serial with the SD file service (`tools/sdfiles.py`, see [SD_FORMAT.md](SD_FORMAT.md) and [PROTOCOL.md section 2](PROTOCOL.md#sd-file-service-permanent-keep-it-in-all-future-logger-firmware)).
- The file layout and the CSV columns are in [SD_FORMAT.md](SD_FORMAT.md).

---

## 8. Troubleshooting

| Symptom | What to check |
|---|---|
| No `$PONG` after `$PING` (the logger reports no bridge) | Molex seating (all 4 pins fully in). TX and RX swapped: Molex pin 2 (GPIO26) must go to SuperMini GPIO3, and pin 4 (GPIO34) must come from SuperMini GPIO4. GPIO12 must be driven HIGH by the logger. The bridge must be flashed and running (its USB console prints `# boot rtc_bridge`). |
| No `$PONG`, the bridge LED never flickers, one signal wire idles at ~3 V and the other at 0 V | TX and RX swapped. Swap the two signal wires at the SuperMini. |
| `$PONG` with `NO_RTC`, or `$ERR,NO_RTC` | SDA and SCL on SuperMini GPIO6 and GPIO7. The DS3231 VCC on the 3.3 V pin, and GND on G. |
| `$ERR,I2C` on a GET | The same SDA and SCL check, and the DS3231 power. |
| `$TIME ... OSF` (time not trusted) | After a good NTP sync the logger sends `$SET`, which writes the DS3231 and clears OSF. If OSF comes back after power-off, check the coin cell. |
| `STATUS ... sd=FAIL` or `ERR KT sd` | The card must be FAT32 and no larger than 32 GB. Check that it is seated in the logger's slot and that CS is GPIO5. |
| Upload to the SuperMini fails to connect | Use the boot-mode recovery in [section 6](#6-flashing). |
| Board does not show on the expected port | Check `/dev/serial/by-id/`. The SuperMini should be `/dev/ttyACM*`, the ONE+ `/dev/ttyUSB*`. |

---

## 9. Related documents

| Document | Content |
|---|---|
| [PROTOCOL.md](PROTOCOL.md) | The time link (logger to bridge, UART) and the console link (PC to logger, USB). Every message has an example line. |
| [SD_FORMAT.md](SD_FORMAT.md) | File paths on the card, the key-test CSV header and columns, and the timestamp format. |
| [wiring.svg](wiring.svg) | The wiring diagram used on this page. |
