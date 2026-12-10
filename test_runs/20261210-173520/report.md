# Key test report: 20261210-173520

**Result: PASS**

## Run

| Item | Value |
|---|---|
| Run ID | 20261210-173520 |
| Port | /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0 |
| Logger firmware | 1.0.1 |
| Logger clock source at start | NTP |
| PC NTP synchronized | yes |
| Keys planned | 500 |
| Interval (ms) | 20.0 |
| Key bytes | 8 |
| Start (UTC) | 2026-12-10T17:35:20.814Z |
| End (UTC) | 2026-12-10T17:35:37.742Z |
| Interrupted | no |

## Counts

| Item | Value |
|---|---|
| Sent (PC) | 500 |
| Logged rows (card) | 500 |
| Matched | 500 |
| Missing (sent, not logged) | 0 |
| Unexpected (logged, never sent) | 0 |
| Duplicated keys in log | 0 |
| Out-of-order (inversions) | 0 |
| Logger `count` | 500 |
| Logger `bad` | 0 |
| Logger `rx_overflow` | 0 |
| Malformed CSV rows | 0 |
| Unparseable timestamps | 0 |

## Clock source

Sources in log: NTP=500

Records with source NONE: 0

## Timestamp difference (logger - PC), ms

| n | min | max | mean | median | p95 | stddev |
|---|---|---|---|---|---|---|
| 500 | -12 | -10 | -11.53 | -12.00 | -11 | 0.58 |

Note: diff_ms includes the USB-serial latency and the logger loop latency, and is only meaningful when both clocks are NTP-synced. p95 is nearest-rank.

Histogram (5 ms buckets, non-empty only):

| bucket (ms) | count |
|---|---|
| [-15, -10) | 478 |
| [-10, -5) | 22 |

### 10 largest diffs (by absolute value)

| key | logged seq | diff_ms |
|---|---|---|
| 29c3bd6be6e50e59 | 1 | -12 |
| 9b9cbd41f4c9b5f0 | 2 | -12 |
| b2f1eef072fa4ac1 | 4 | -12 |
| dd1d95f5e8c1406f | 6 | -12 |
| 5d2a45edcb8fa3a6 | 7 | -12 |
| fdfe1ef9e0289362 | 8 | -12 |
| 344170fadd6c6ae8 | 10 | -12 |
| 93e83c2315d6ffc5 | 14 | -12 |
| 00062c5b9d6cf1e7 | 15 | -12 |
| 5237deab09476802 | 16 | -12 |

## Missing keys

None.

## Unexpected keys

None.

## Duplicates

None.
