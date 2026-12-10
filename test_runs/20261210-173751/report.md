# Key test report: 20261210-173751

**Result: PASS**

## Run

| Item | Value |
|---|---|
| Run ID | 20261210-173751 |
| Port | /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0 |
| Logger firmware | 1.0.1 |
| Logger clock source at start | NTP |
| PC NTP synchronized | yes |
| Logger reset before run | no |
| Keys planned | 500 |
| Interval (ms) | 10.0 |
| Key bytes | 8 |
| Start (UTC) | 2026-12-10T17:37:51.844Z |
| End (UTC) | 2026-12-10T17:37:57.560Z |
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
| 500 | -61 | -61 | -61.00 | -61.00 | -61 | 0.00 |

Note: diff_ms includes the USB-serial latency and the logger loop latency, and is only meaningful when both clocks are NTP-synced. p95 is nearest-rank.

Histogram (5 ms buckets, non-empty only):

| bucket (ms) | count |
|---|---|
| [-65, -60) | 500 |

### 10 largest diffs (by absolute value)

| key | logged seq | diff_ms |
|---|---|---|
| 1358bf56e9a755fd | 1 | -61 |
| 57859c0401c4aced | 2 | -61 |
| de7c553c643263f6 | 3 | -61 |
| fc68f2d389d148cc | 4 | -61 |
| 86d8ec31005b49a8 | 5 | -61 |
| 09584dabce57999f | 6 | -61 |
| 3fd7dd32277840eb | 7 | -61 |
| 637d860675c0cc7c | 8 | -61 |
| ac9f76844969be84 | 9 | -61 |
| a2d063e3e8766ec6 | 10 | -61 |

## Missing keys

None.

## Unexpected keys

None.

## Duplicates

None.
