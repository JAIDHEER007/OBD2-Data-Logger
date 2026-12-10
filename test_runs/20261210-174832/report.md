# Key test report: 20261210-174832

**Result: PASS**

## Run

| Item | Value |
|---|---|
| Run ID | 20261210-174832 |
| Port | /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0 |
| Logger firmware | 1.0.1 |
| Logger clock source at start | NTP |
| PC NTP synchronized | yes |
| Logger reset before run | no |
| Keys planned | 1000 |
| Interval (ms) | 10.0 |
| Key bytes | 8 |
| Start (UTC) | 2026-12-10T17:48:32.246Z |
| End (UTC) | 2026-12-10T17:48:43.039Z |
| Interrupted | no |

## Counts

| Item | Value |
|---|---|
| Sent (PC) | 1000 |
| Logged rows (card) | 1000 |
| Matched | 1000 |
| Missing (sent, not logged) | 0 |
| Unexpected (logged, never sent) | 0 |
| Duplicated keys in log | 0 |
| Out-of-order (inversions) | 0 |
| Logger `count` | 1000 |
| Logger `bad` | 0 |
| Logger `rx_overflow` | 0 |
| Malformed CSV rows | 0 |
| Unparseable timestamps | 0 |

## Clock source

Sources in log: NTP=1000

Records with source NONE: 0

## Timestamp difference (logger - PC), ms

| n | min | max | mean | median | p95 | stddev |
|---|---|---|---|---|---|---|
| 1000 | -126 | -125 | -125.97 | -126.00 | -126 | 0.17 |

Note: diff_ms includes the USB-serial latency and the logger loop latency, and is only meaningful when both clocks are NTP-synced. p95 is nearest-rank.

Histogram (5 ms buckets, non-empty only):

| bucket (ms) | count |
|---|---|
| [-130, -125) | 972 |
| [-125, -120) | 28 |

### 10 largest diffs (by absolute value)

| key | logged seq | diff_ms |
|---|---|---|
| ceafeba706778477 | 1 | -126 |
| 53644e2a2d2035a5 | 2 | -126 |
| fbe1657c943e4554 | 3 | -126 |
| f9606a838fb0b2d6 | 4 | -126 |
| c131839c9cef8467 | 5 | -126 |
| 1f17e9724e087a41 | 6 | -126 |
| a0fb93a988f6b46b | 7 | -126 |
| 58e6d1de9b226970 | 8 | -126 |
| 976d41540a149ed6 | 9 | -126 |
| 5be9370c412b954f | 10 | -126 |

## Missing keys

None.

## Unexpected keys

None.

## Duplicates

None.
