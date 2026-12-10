# SD card format: DS3231_rtc_uart stage

- Card: 32 GB microSD (the ONE+ maximum), **FAT32**, SPI mode (CS = GPIO5).
- The card stays in the logger. Files are read over USB serial with the SD file service (`tools/sdfiles.py`, see [PROTOCOL.md](PROTOCOL.md)).

## Directories
| Path | Content |
|---|---|
| `/keytest/` | One CSV per key-test run, created by `KT START <run_id>` |

The logger creates `/keytest/` if it is missing.

## `/keytest/<run_id>.csv`
UTF-8/ASCII, `\n` line endings. The first line is the header:

```
seq,key,logger_utc,source
1,9f3a1c0de4b27a55,2026-12-10T08:20:00.153Z,NTP
2,01b7e2c4aa9d3f60,2026-12-10T08:20:00.204Z,NTP
```

| Column | Type | Meaning |
|---|---|---|
| `seq` | int, from 1 | The order in which the logger received the line |
| `key` | hex string | The key exactly as received |
| `logger_utc` | `YYYY-MM-DDTHH:MM:SS.mmmZ` | Logger system time (UTC) when the line's `\n` was received |
| `source` | `NTP` / `RTC` / `NONE` | The clock source at that moment. `NONE` means unsynced: the timestamp is not trustworthy |
