# Tick-to-trade latency

- Machine: Apple M5 Pro
- Compiler: clang 21.0.0 (clang-2100.1.1.101)
- Commit: 1bdb331
- Clock: resolution 41.7 ns, read cost 20.6 ns
- Threads: gateway, matching, publisher not pinned; idle policy spin; pinned 0 of 3 (this OS cannot pin threads)
- Samples: 100000 after 10000 warm-up round trips each (exchange run 5.8 s)

Client send() of an order until the datagram it causes is received:

| Path | p50 | p90 | p99 | p99.9 | max | mean |
|---|---:|---:|---:|---:|---:|---:|
| exchange: gateway -> matching -> publisher, Trade datagram | 19.50 µs | 33.46 µs | 59.67 µs | 99.38 µs | 1058.58 µs | 22.39 µs |
| socket baseline: one thread, TCP read -> UDP send | 18.50 µs | 19.17 µs | 23.33 µs | 48.79 µs | 129.71 µs | 18.68 µs |

Exchange minus baseline at p50: 1.00 µs

## Runs 2 and 3 (same binary, same session)

| Path | p50 | p90 | p99 | p99.9 | max | mean |
|---|---:|---:|---:|---:|---:|---:|
| exchange: gateway -> matching -> publisher, Trade datagram | 18.25 µs | 23.12 µs | 42.12 µs | 69.92 µs | 200.17 µs | 19.68 µs |
| socket baseline: one thread, TCP read -> UDP send | 18.50 µs | 19.42 µs | 39.17 µs | 65.71 µs | 125.71 µs | 19.11 µs |

Exchange minus baseline at p50: -0.25 µs

| Path | p50 | p90 | p99 | p99.9 | max | mean |
|---|---:|---:|---:|---:|---:|---:|
| exchange: gateway -> matching -> publisher, Trade datagram | 19.25 µs | 27.83 µs | 62.33 µs | 118.54 µs | 5637.46 µs | 21.69 µs |
| socket baseline: one thread, TCP read -> UDP send | 18.50 µs | 19.25 µs | 23.33 µs | 37.58 µs | 115.50 µs | 18.60 µs |

Exchange minus baseline at p50: 0.75 µs

## Notes

- Load average about 3 during the runs (other processes on the machine); threads are not pinned
  because macOS cannot bind threads to cores. The tails vary between runs; the p50 does not.
- At the median the exchange costs the same as the bare socket path within 1 µs: the time is
  spent in the macOS loopback TCP and UDP stacks (send, wakeup, receive), not in the pipeline.
- The exchange widens the tail (p99 42-62 µs against 23-39 µs) because three threads spin and
  each must be scheduled on a core, and the gateway polls with a kqueue syscall per loop.
- Closed loop with one order in flight: no queueing, so coordinated omission does not apply.

Reproduce:

```bash
./build/release/apps/bench_tick_to_trade --out benchmarks/results/tick-to-trade.md
```
