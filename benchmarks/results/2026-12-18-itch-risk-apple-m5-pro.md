# ITCH parser throughput and pre-trade risk check cost

- change: `feed::parse_itch_message` (`src/feed/itch.cpp`) decodes NASDAQ TotalView-ITCH 5.0
  messages; `risk::RiskChecker` (`src/risk/risk_checker.cpp`) checks order size, worst-case
  position and price band. The matching engine is not changed, and neither is on its path.
- built from the working tree on branch `itch-parser` before commit, so the reports say the base
  commit `42b6460`.
- machine: Apple M5 Pro, clang 21.0.0 (clang-2100.1.1.101), Release (`ci-release` preset). Thread
  not pinned (macOS has no affinity API). Load average about 6 during the runs (other work on the
  machine).
- method: `bench_itch` and `bench` with default options, two runs each, alternating.

## ITCH parser

Synthetic stream, seed 1: 5,000,000 messages, 154.5 MB, 30.9 bytes per message with its 2-byte
length prefix. Mix: A 38.1%, F 2.0%, E 5.4%, C 0.6%, X 2.0%, D 39.9%, U 10.0%, P 1.0%, I 1.0%.
Single thread, median of 11 passes. Every pass parsed all 4,900,167 book messages, none malformed,
and the rebuilt book held the expected 9,971 orders.

| Pass | ns/message (run 1 / run 2) | M messages/s | GB/s | range (ns/message) |
|---|---:|---:|---:|---:|
| framing only | 2.71 / 2.70 | 368.9 / 370.2 | 11.40 / 11.44 | 2.70-2.72 |
| parse | 9.68 / 9.61 | 103.3 / 104.1 | 3.19 / 3.22 | 9.56-9.79 |
| parse + apply to book | 27.20 / 27.15 | 36.8 / 36.8 | 1.14 / 1.14 | 26.92-27.53 |

`framing only` walks the length prefixes and reads each type byte. The stream is generated and
in memory: this is not a measurement of a real NASDAQ day, whose mix, symbol count and book sizes
differ, and it includes no file or network I/O.

## Risk check

The 652,254 new orders of the `bench` flow (seed 1), one timed batch, median of 5. Limits are wide,
so 99.1% are accepted and run every rule; the rest have invalid prices outside the band.
`on_fill` runs for orders that traded on arrival.

| Clients | check (run 1 / run 2) | check + on_fill | allocations |
|---:|---:|---:|---:|
| 4 | 2.75 / 2.90 ns | 3.97 / 3.94 ns | 0 |
| 1000 | 2.77 / 3.05 ns | 4.05 / 4.02 ns | 0 |

These are batch averages: consecutive checks overlap in the pipeline, so one isolated check takes
longer than 3 ns from start to finish. In the same runs the engine took 27.7 ns per command
without risk checks.
