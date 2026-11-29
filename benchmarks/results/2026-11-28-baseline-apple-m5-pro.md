# Ordo benchmark

- commit: `d7271a9`
- machine: Apple M5 Pro
- compiler: clang 21.0.0 (clang-2100.1.1.101)
- flow: seed 1, 200000 warm-up + 1000000 measured commands
- clock: steady_clock, resolution 43.0 ns, 20.8 ns per read. Per-command samples are multiples of the resolution and include one read; the batch throughput below is not affected

## Latency per command (ns)

| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |
|---|---:|---:|---:|---:|---:|---:|---:|
| new order, rests | 441546 | 42 | 83 | 125 | 1208 | 142417 | 1.65 |
| new order, trades | 86449 | 83 | 208 | 667 | 1292 | 13084 | 0.06 |
| cancel | 261625 | 42 | 83 | 84 | 1250 | 9334 | 0.00 |
| modify | 159082 | 83 | 125 | 209 | 1291 | 11083 | 1.01 |
| rejected | 51298 | 41 | 42 | 42 | 1208 | 11375 | 0.00 |
| **all** | 1000000 | 42 | 84 | 209 | 1250 | 142417 | 0.89 |

## Throughput

- median of 5 batches: **65.0 ns per command, 15.38M commands/s**
- fastest 64.8 ns, slowest 65.2 ns per command

checksum 16386025

## Notes

- Second run on the same machine: 63.9 ns per command (15.65M/s), all-command p99 208 ns, p99.9 1209 ns. The two runs agree within 2%.
- The p99.9 of about 1.2 us is the same for every command type, which points at the OS (timer interrupts, scheduling) rather than the engine; the max values are single preemptions.
- macOS cannot pin a thread to a core. Tail numbers should be repeated on Linux with an isolated, pinned core.
- Baseline data structures: `std::map` levels, `std::list` queues, `std::unordered_map` id index.
