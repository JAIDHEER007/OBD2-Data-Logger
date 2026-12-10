# Key test report: 20261210-173743

**Result: PASS**

## Run

| Item | Value |
|---|---|
| Run ID | 20261210-173743 |
| Port | /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0 |
| Logger firmware | 1.0.1 |
| Logger clock source at start | NTP |
| PC NTP synchronized | yes |
| Logger reset before run | no |
| Keys planned | 500 |
| Interval (ms) | 10.0 |
| Key bytes | 8 |
| Start (UTC) | 2026-12-10T17:37:43.879Z |
| End (UTC) | 2026-12-10T17:37:49.590Z |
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
| 500 | -62 | -61 | -61.56 | -62.00 | -61 | 0.50 |

Note: diff_ms includes the USB-serial latency and the logger loop latency, and is only meaningful when both clocks are NTP-synced. p95 is nearest-rank.

Histogram (5 ms buckets, non-empty only):

| bucket (ms) | count |
|---|---|
| [-65, -60) | 500 |

### 10 largest diffs (by absolute value)

| key | logged seq | diff_ms |
|---|---|---|
| 686e0130020c7d0e | 2 | -62 |
| 74f559e4e05f0e0a | 4 | -62 |
| 15c49987140a09dd | 5 | -62 |
| 7c19d05e99e3bb84 | 6 | -62 |
| 9f4200bf13e47f69 | 7 | -62 |
| d0c2cff7df13f030 | 9 | -62 |
| 08e155a5f6ee4d92 | 10 | -62 |
| da09a9aad719a46f | 11 | -62 |
| f5c003b7e4adfdba | 12 | -62 |
| 14bba15809e22a11 | 15 | -62 |

## Missing keys

None.

## Unexpected keys

None.

## Duplicates

None.
