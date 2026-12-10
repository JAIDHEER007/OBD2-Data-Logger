# Key test report: 20261210-173539

**Result: PASS**

## Run

| Item | Value |
|---|---|
| Run ID | 20261210-173539 |
| Port | /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0 |
| Logger firmware | 1.0.1 |
| Logger clock source at start | NTP |
| PC NTP synchronized | yes |
| Keys planned | 3000 |
| Interval (ms) | 5.0 |
| Key bytes | 8 |
| Start (UTC) | 2026-12-10T17:35:39.988Z |
| End (UTC) | 2026-12-10T17:36:04.801Z |
| Interrupted | no |

## Counts

| Item | Value |
|---|---|
| Sent (PC) | 3000 |
| Logged rows (card) | 3000 |
| Matched | 3000 |
| Missing (sent, not logged) | 0 |
| Unexpected (logged, never sent) | 0 |
| Duplicated keys in log | 0 |
| Out-of-order (inversions) | 0 |
| Logger `count` | 3000 |
| Logger `bad` | 0 |
| Logger `rx_overflow` | 0 |
| Malformed CSV rows | 0 |
| Unparseable timestamps | 0 |

## Clock source

Sources in log: NTP=3000

Records with source NONE: 0

## Timestamp difference (logger - PC), ms

| n | min | max | mean | median | p95 | stddev |
|---|---|---|---|---|---|---|
| 3000 | -63 | -55 | -62.87 | -63.00 | -62 | 0.55 |

Note: diff_ms includes the USB-serial latency and the logger loop latency, and is only meaningful when both clocks are NTP-synced. p95 is nearest-rank.

Histogram (5 ms buckets, non-empty only):

| bucket (ms) | count |
|---|---|
| [-65, -60) | 2985 |
| [-60, -55) | 11 |
| [-55, -50) | 4 |

### 10 largest diffs (by absolute value)

| key | logged seq | diff_ms |
|---|---|---|
| e0d5db10d57681a2 | 1 | -63 |
| 8d3287563a3f644e | 2 | -63 |
| ae47a9a37cd0140f | 3 | -63 |
| bac8feb3609f470e | 4 | -63 |
| 8741cf560df59528 | 5 | -63 |
| 9f3819cdd439c82e | 6 | -63 |
| 94071015567824a8 | 7 | -63 |
| 86dc15ce7acef2a2 | 8 | -63 |
| 1a9a097271757812 | 9 | -63 |
| f23bcb3f73d57749 | 11 | -63 |

## Missing keys

None.

## Unexpected keys

None.

## Duplicates

None.
