# Key test report: 20261210-171520

**Result: PASS**

## Run

| Item | Value |
|---|---|
| Run ID | 20261210-171520 |
| Port | /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0 |
| Logger firmware | 1.0.0 |
| Logger clock source at start | NTP |
| PC NTP synchronized | yes |
| Keys planned | 500 |
| Interval (ms) | 20.0 |
| Key bytes | 8 |
| Start (UTC) | 2026-12-10T17:15:20.781Z |
| End (UTC) | 2026-12-10T17:15:41.624Z |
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
| 500 | -16 | -15 | -15.84 | -16.00 | -15 | 0.36 |

Note: diff_ms includes the USB-serial latency and the logger loop latency, and is only meaningful when both clocks are NTP-synced. p95 is nearest-rank.

Histogram (5 ms buckets, non-empty only):

| bucket (ms) | count |
|---|---|
| [-20, -15) | 422 |
| [-15, -10) | 78 |

### 10 largest diffs (by absolute value)

| key | logged seq | diff_ms |
|---|---|---|
| b5efa5e014004c6d | 2 | -16 |
| 6ca428491e68ed00 | 4 | -16 |
| 05948e9fb7d71169 | 5 | -16 |
| be92d863380ff8f2 | 6 | -16 |
| a6bee11f9f28c537 | 7 | -16 |
| 8a021dd74099a525 | 8 | -16 |
| d90e5d41a4617bc2 | 9 | -16 |
| 6328b5e235fe39fe | 10 | -16 |
| ece11cb39ef85ab1 | 11 | -16 |
| 8a208fd5cd965c44 | 12 | -16 |

## Missing keys

None.

## Unexpected keys

None.

## Duplicates

None.
