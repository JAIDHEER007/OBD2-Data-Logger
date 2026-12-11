# Protocols: DS3231_rtc_uart stage

There are two serial links:

1. **Time link**: logger (Freematics ONE+) ↔ RTC bridge (ESP32-C3 SuperMini + DS3231), over the Molex UART.
2. **Console link**: PC ↔ logger, over the ONE+ USB serial. It carries the commands, the key test and the SD file service.

All timestamps are **UTC**. Full form, with milliseconds: `YYYY-MM-DDTHH:MM:SS.mmmZ`. Seconds form, used on the time link only: `YYYY-MM-DDTHH:MM:SSZ`.

---

## 1. Time link (logger ↔ bridge)

| Item | Value |
|---|---|
| UART | 115200 baud, 8N1, 3.3 V logic |
| Logger side | `HardwareSerial(1)`, RX = GPIO34, TX = GPIO26 |
| Bridge side | `HardwareSerial(1)`, RX = GPIO3, TX = GPIO4 |
| Power | the logger drives GPIO12 HIGH (Molex 5 V on), then waits for `$PONG` |
| Framing | one ASCII line per message: `$<BODY>*<CK>\n` (`\r` before `\n` is tolerated) |
| Checksum | `CK` = XOR of every byte of `BODY` (between `$` and `*`), 2 uppercase hex digits (NMEA style) |
| Max line | 80 bytes. Longer lines are discarded. |
| Fields | separated by `,` |

A line with a bad or missing checksum is answered with `$ERR,CKSUM*CK`. The bridge's **USB console** also accepts the same commands *without* `*CK` (for bench testing from a terminal) and replies with checksummed lines.

All constants (command names, status words, timeouts, baud rate, pins) live in `common/include/timelink_protocol.h`. The checksum helper and the line builder/parser live there too, as `static inline` functions, so both sides share one implementation.

### Commands (the logger is the master; the bridge only replies)

| Request | Reply | Meaning |
|---|---|---|
| `$PING*CK` | `$PONG,<fw_version>,<rtc>*CK` | The bridge is alive. `rtc` = `RTC_OK` (DS3231 found on I2C) or `NO_RTC`. |
| `$GET*CK` | `$TIME,<iso_s>,<status>*CK` | Read the DS3231. **Sent on the seconds edge** (see below). |
| `$SET,<iso_s>*CK` | `$ACK,SET,<iso_s>*CK` | Write the DS3231 immediately and clear the OSF flag. |
| `$TEMP*CK` | `$TEMP,<celsius_x100>*CK` | The DS3231 die temperature, for diagnostics. |
| anything else | `$ERR,<reason>*CK` | `reason` is one of `CKSUM`, `UNKNOWN`, `BADARG`, `NO_RTC`, `I2C`, `TOOLONG` |

After power-up the bridge sends `$HB,<uptime_ms>*CK` every 250 ms for at most 30 s, or until its first valid request (wiring diagnostic). The logger ignores it.

`<status>` in `$TIME`:
- `OK`: the time is valid.
- `OSF`: the DS3231 oscillator-stop flag is set (it lost power with no battery, or was never set). The time is **not trustworthy**, and the logger must not use it.

### Sub-second alignment (the DS3231 only has 1 s resolution)
- **GET**: the bridge does not reply straight away. It polls the DS3231 seconds register (≈1 ms period) until the seconds value changes, then replies at once with the *new* second. The reply line therefore marks a second boundary, to within a few ms. Timeout: if the second hasn't changed within 1100 ms, it replies `$ERR,I2C`. The logger timestamps the moment the `$` of the reply is received, subtracts the UART transmit time of the line (bytes × 10 / 115200 s), and sets the system clock to `iso_s + .000` at that instant.
- **SET**: the logger sends `$SET` so that the line *ends* right on a second boundary of its (NTP-synced) system clock. It starts transmitting at `next_second − tx_time(line)` and puts that next second in `<iso_s>`. The bridge writes the DS3231 as soon as it has parsed the line (< 2 ms).
- After a SET, the logger does a GET and reports the error `sys_minus_rtc_ms` on its console.

### Timeouts and retries (logger side)
| Step | Timeout | Retries |
|---|---|---|
| After GPIO12 HIGH, before the first PING | 1000 ms wait | none |
| PING → PONG | 300 ms | up to 10 (about 3 s total) |
| GET → TIME | 1500 ms | 2 |
| SET → ACK | 300 ms | 2 |

### Example
```
logger → $PING*10
bridge → $PONG,1.0.0,RTC_OK*3A
logger → $GET*56
bridge → $TIME,2026-12-10T08:15:31Z,OK*15
logger → $SET,2026-12-10T08:16:00Z*5B
bridge → $ACK,SET,2026-12-10T08:16:00Z*1E
```
(The checksums shown are illustrative. They are computed by the shared helper.)

### Hot-plug (logger side)
The bridge is not only probed at boot: the logger's `loop()` runs a non-blocking reader on the time link and a two-state machine, `DETACHED` / `ATTACHED`. The reader accepts only lines with a valid checksum. It runs only while no blocking request is in flight; each blocking request flushes stale input first and cancels a background PING.

- **Power gating.** Plugging or unplugging the Molex while its 5 V is live can brown out the ONE+, so the connector is never left live without a bridge. `DETACHED` means the Molex 5 V (GPIO12) is **off**; the logger finds a bridge by switching power on. Power-on is a soft start (20 kHz PWM, duty 0 -> 100 % over 20 ms, then plain HIGH).
- **Probe cycle.** In `DETACHED`, every 5 s: power on (soft start), listen up to 500 ms for a valid `$HB` or a PONG (one background PING is sent at +250 ms, for a bridge on old firmware without `$HB`). If either arrives the power stays on and the attach procedure runs. Otherwise power goes off again.
- **Health PING.** In `ATTACHED` (power on), every 2 s. 3 consecutive misses -> `DETACHED`, power off (`# bridge detached`, `STATUS bridge state=NO_BRIDGE power=off`). A `$HB` received while `ATTACHED` means the bridge rebooted: the attach procedure runs again.
- **Attach procedure** (blocks up to about 3 s): PING (fw, `RTC_OK`/`NO_RTC`), then if `RTC_OK` a GET. If the clock source is NTP and the status is `OK` or `OSF`, the logger does SET on the second edge plus a verify GET. If the source is not NTP and the status is `OK`, the DS3231 time is applied to the system clock (source = RTC). `OSF` without NTP is not used. Then it queues `STATUS bridge ...` (section 2). The boot sequence uses the same procedure (power on with a soft start, wait 1 s, detect; if nothing answers: power off and `DETACHED`). A failed attach powers off and returns to `DETACHED`.
- **Key test.** No probe cycles and no power switching at all (a supply dip must never hit a test). The reader and the health PINGs of an `ATTACHED` bridge keep running (a few bytes, never blocking, never printing). A detach during the key test leaves the power **on** until `KT STOP`, then powers off. The attach procedure is **deferred** while the key test is active and runs right after `KT STOP`. State changes during the key test are only recorded; their STATUS lines go out after `KT STOP`.
- **Hourly re-SET.** When an NTP sync (multi-sample client) happens, the bridge is `ATTACHED` with `RTC_OK` and the key test is not active, the logger does SET + verify, at most once per 30 min (a SET at boot, attach or `SYNC` counts). Result: `STATUS rtc_set ...`.

### Bridge USB console (debug only)
The bridge prints debug lines starting with `# ` on USB CDC, e.g. `# boot rtc_bridge 1.0.0`, `# rtc RTC_OK time=2026-12-10T08:15:31Z osf=0 temp=24.25`, and one `# rx ...` / `# tx ...` line per time-link message.

---

## 2. Console link (PC ↔ logger)

| Item | Value |
|---|---|
| Port | ONE+ USB serial, 115200 8N1 |
| Requests | one ASCII line per command, ending in `\n` (`\r\n` accepted). Maximum 200 bytes. |
| Replies | a line starting with `OK <CMD>` or `ERR <CMD> <reason>`, where `<CMD>` is the request's first word |
| Debug lines | start with `# `. Clients ignore them. They are never printed during a `GET` transfer or while key-test mode is active (only key-test errors are allowed, also with `# `). |
| Status lines | `STATUS ...` lines are sent unprompted at the end of boot and after each sync |

The ONE+ auto-reset circuit (CH340 DTR/RTS) resets the ESP32 if only one of the two lines is asserted. PC tools open the port with DTR and RTS **both asserted**, which doesn't reset it on open or on close (verified on hardware); `--reset` reboots it on purpose. They then send `HELLO` until they get an answer (allowing up to 60 s for boot plus WiFi/NTP).

### Boot status line
```
STATUS ready fw=1.0.0 source=NTP time=2026-12-10T08:15:30.123Z sd=OK bridge=RTC_OK
```
`source` ∈ `NTP` | `RTC` | `NONE`; `sd` ∈ `OK` | `FAIL`; `bridge` ∈ `RTC_OK` | `NO_RTC` | `NO_BRIDGE`.

### Unsolicited status lines
Besides `STATUS ready` and `STATUS sync`, the logger queues (up to 8) and prints these when idle: never during the key test and never during a `GET` transfer.
```
STATUS bridge state=<RTC_OK|NO_RTC> fw=<ver> rtc_set=<OK|FAIL|SKIP> sys_minus_rtc_ms=<n|NA> source=<NTP|RTC|NONE> power=on
STATUS bridge state=NO_BRIDGE power=off
STATUS rtc_set ok sys_minus_rtc_ms=<n|NA>
STATUS rtc_set fail
STATUS ntp offset_ms=<+/-x.y> delay_ms=<x.y> server=<name> samples=<ok>
```
The first is sent after every attach (plug-in, bridge reboot, `$HB`). The second when the bridge is declared detached (or an attach fails while it was attached). The `rtc_set` lines follow the hourly NTP re-set, and `STATUS ntp` reports that periodic sync (offset applied, delay and server of the winning sample, number of usable samples). `HELLO` and `STATUS ready` report the live bridge state in `bridge=`.

### General commands
| Request | Reply |
|---|---|
| `HELLO` | `OK HELLO fw=<ver> source=<src> time=<iso_ms> sd=<OK/FAIL> bridge=<state> bridge_pwr=<on/off>` |
| `TIME` | `OK TIME <iso_ms> source=<src>` |
| `RTC` | `OK RTC <iso_s> status=<OK/OSF> sys_minus_rtc_ms=<int>` (a fresh GET), or `ERR RTC <reason>` |
| `SYNC` | re-runs NTP, then sets the RTC: `OK SYNC source=<src> ntp=<OK/FAIL> rtc_set=<OK/FAIL/SKIP> sys_minus_rtc_ms=<int>` |
| `NTP` | runs a multi-sample NTP sync now (no RTC work): `OK NTP offset_ms=<+/-x.y> delay_ms=<x.y> server=<name> stratum=<n> samples=<ok>/<total> spread_ms=<x.y> applied=<step/slew>`, or `ERR NTP <nowifi/fail/busy>` (`busy` during the key test) |

**Time sync.** The logger runs its own NTP client (no SNTP daemon): 8 samples round-robin over `time.google.com`, `time.cloudflare.com`, `pool.ntp.org` and `time.nist.gov`, about 150 ms apart. The sample with the **minimum round-trip delay** wins (its offset error is at most delay/2); `spread_ms` is the offset spread of the 3 lowest-delay samples, as a sanity check. The clock is stepped on the first sync after boot or when the offset exceeds 5 ms, otherwise slewed. Syncs run at boot once WiFi is up, then hourly, on WiFi reconnect and on `SYNC`/`NTP`. A failed sync is retried after 60 s (up to 5 times, then hourly). A sync blocks for about 1.5 s (worst case ~5 s), so it is **deferred until `KT STOP`** while the key test is active.

### Key test
| Request | Reply |
|---|---|
| `KT START <run_id>` | `OK KT START path=/keytest/<run_id>.csv source=<src>`. `run_id` matches `[A-Za-z0-9_-]{1,32}`. Errors: `ERR KT exists`, `ERR KT sd`, `ERR KT active`, `ERR KT badarg`. |
| `K <key>` (only while active) | **no reply**. `key` matches `[0-9a-f]{1,64}`. |
| `KT STOP` | `OK KT STOP count=<n> bad=<n> rx_overflow=<n> path=<path>` |

- When the logger has received a full `K` line (the `\n`), it takes a UTC timestamp with `gettimeofday` and queues the record. The SD writer appends queued records and **flushes after each batch** (at most every 50 ms, and always at `KT STOP`). The file is closed at `KT STOP`.
- `bad` counts malformed lines received in key-test mode (they are not written). `rx_overflow` counts UART RX overflow/buffer-full events (from `onReceiveError`). Both must be 0 for a clean run.
- Every other command except `KT STOP`, `TIME` and `HELLO` gets `ERR <CMD> busy` while key-test mode is active.

### SD file service (permanent: keep it in all future logger firmware)
Paths are absolute, use `/` as separator, and are limited to 96 chars. `..` is rejected (`ERR <CMD> badpath`).

| Request | Reply |
|---|---|
| `DF` | `OK DF type=<SDHC/SDSC/...> fs=<FAT32/...> total_mb=<n> used_mb=<n>` |
| `LS [dir]` | `OK LS <dir>`, then one line per entry: `F <path> <size_bytes>` or `D <path>`, then `END LS count=<n>`. `dir` defaults to `/`. Not recursive. |
| `GET <path>` | `OK GET <path> size=<n>`, then **exactly n raw bytes**, then `\nEND GET crc32=<8 hex>` (CRC-32/ISO-HDLC, the same as Python `zlib.crc32`). Errors: `ERR GET notfound` / `ERR GET isdir`. |
| `RM <path>` | `OK RM <path>`. Files only (no directories, nothing recursive). Refused for a file the key test has open. |

The PC reads `size` bytes exactly, then the `END` line, and checks the CRC.

### Example session
```
PC → HELLO
LG ← OK HELLO fw=1.0.0 source=NTP time=2026-12-10T08:20:00.010Z sd=OK bridge=RTC_OK
PC → KT START 20261210-082000
LG ← OK KT START path=/keytest/20261210-082000.csv source=NTP
PC → K 9f3a1c0de4b27a55
PC → K 01b7e2c4aa9d3f60
PC → KT STOP
LG ← OK KT STOP count=2 bad=0 rx_overflow=0 path=/keytest/20261210-082000.csv
PC → GET /keytest/20261210-082000.csv
LG ← OK GET /keytest/20261210-082000.csv size=135
LG ← <135 bytes>
LG ← END GET crc32=1A2B3C4D
```
