# Flat id index and direct event sink: before and after

- change 1 (flat index): the order id -> pool slot index moves from a node-based
  `std::pmr::unordered_map` to `book::IdIndex`, one open-addressing table (linear probing,
  Fibonacci hashing, at most half full, backward-shift deletion).
- change 2 (direct sink): `MatchingEngine` becomes `BasicMatchingEngine<Sink>`. With a concrete
  sink type each event is a direct, inlinable call that receives the concrete event struct; the
  virtual `EventSink` path (one virtual call and one `Event` variant per event) remains as
  `MatchingEngine = BasicMatchingEngine<EventSink>`. The benchmark measures both with one binary:
  `bench` (direct) and `bench --virtual-sink`.
- base: `0ccea94` (branch `order-pool`). After: branch `flat-index` on top of it (built from the
  working tree before commit, so its reports also say `0ccea94`).
- machine: Apple M5 Pro, clang 21.0.0 (clang-2100.1.1.101), Release
- flow: seed 1, 200000 warm-up + 1000000 measured commands; all 33 runs produce checksum 16386025
- method: 11 runs of each build, interleaved (base, index + virtual sink, index + direct sink,
  base, ...) on the same machine in the same session. Load average 3-5 during the runs.

## Throughput (median of 5 batches per run, ns per command), all 11 runs sorted

| Build | fastest | median | slowest |
|---|---:|---:|---:|
| base (`unordered_map` index, virtual sink) | 35.1 | 35.4 | 35.9 |
| flat index, virtual sink | 33.2 | 33.4 | 36.1 |
| flat index, direct sink | 27.4 | 27.5 | 28.1 |

```
base:            35.1 35.2 35.3 35.3 35.3 35.4 35.5 35.6 35.8 35.9 35.9
index+virtual:   33.2 33.2 33.3 33.3 33.3 33.4 33.4 33.4 33.8 33.8 36.1
index+direct:    27.4 27.4 27.4 27.4 27.5 27.5 27.5 27.5 27.6 27.6 28.1
```

Fastest runs: **35.1 -> 33.2 ns per command (-5%) from the flat index, then -> 27.4 ns (-22% in
total) from the direct sink.** Medians agree: 35.4 -> 33.4 -> 27.5. Apart from one 36.1 ns outlier of the virtual-sink build, the three builds' runs do not overlap. The virtual-sink build's
probe forwards each event through `std::visit`, slightly more work than the base's probe, so the
index's share is if anything understated.

Heap allocations per command after warm-up stay at exactly 0 for every command type in all three
builds; `test_allocations` checks this for both the virtual and the direct sink.

Per-command percentiles barely move: most commands already take less than one 42 ns clock tick.
The p99 of trading orders drops from 375 to 209 ns in the fastest runs, which fits the direct
sink, since trades emit the most events per command.

## Fastest base run (full output)

- clock: steady_clock, resolution 41.7 ns, 19.1 ns per read. Per-command samples are multiples of the resolution and include one read; the batch throughput below is not affected

### Latency per command (ns)

| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |
|---|---:|---:|---:|---:|---:|---:|---:|
| new order, rests | 441546 | 42 | 42 | 42 | 1000 | 14959 | 0.00 |
| new order, trades | 86449 | 42 | 84 | 375 | 1166 | 2375 | 0.00 |
| cancel | 261625 | 41 | 42 | 42 | 1000 | 8167 | 0.00 |
| modify | 159082 | 42 | 42 | 84 | 1125 | 2459 | 0.00 |
| rejected | 51298 | 41 | 42 | 42 | 1000 | 2917 | 0.00 |
| **all** | 1000000 | 42 | 42 | 84 | 1042 | 14959 | 0.00 |

### Throughput

- median of 5 batches: **35.1 ns per command, 28.51M commands/s**
- fastest 35.0 ns, slowest 35.1 ns per command

checksum 16386025

## Fastest flat index, virtual sink run (full output)

- clock: steady_clock, resolution 41.7 ns, 19.1 ns per read. Per-command samples are multiples of the resolution and include one read; the batch throughput below is not affected

### Latency per command (ns)

| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |
|---|---:|---:|---:|---:|---:|---:|---:|
| new order, rests | 441546 | 41 | 42 | 42 | 1000 | 13125 | 0.00 |
| new order, trades | 86449 | 42 | 84 | 333 | 1042 | 2375 | 0.00 |
| cancel | 261625 | 41 | 42 | 42 | 1000 | 9166 | 0.00 |
| modify | 159082 | 42 | 42 | 84 | 1000 | 6458 | 0.00 |
| rejected | 51298 | 41 | 42 | 42 | 1000 | 3334 | 0.00 |
| **all** | 1000000 | 41 | 42 | 84 | 1000 | 13125 | 0.00 |

### Throughput

- median of 5 batches: **33.2 ns per command, 30.11M commands/s**
- fastest 33.2 ns, slowest 33.3 ns per command

checksum 16386025

## Fastest flat index, direct sink run (full output)

- clock: steady_clock, resolution 41.7 ns, 19.2 ns per read. Per-command samples are multiples of the resolution and include one read; the batch throughput below is not affected

### Latency per command (ns)

| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |
|---|---:|---:|---:|---:|---:|---:|---:|
| new order, rests | 441546 | 41 | 42 | 42 | 958 | 3917 | 0.00 |
| new order, trades | 86449 | 42 | 42 | 209 | 1041 | 3958 | 0.00 |
| cancel | 261625 | 41 | 42 | 42 | 1000 | 7709 | 0.00 |
| modify | 159082 | 41 | 42 | 83 | 1000 | 3958 | 0.00 |
| rejected | 51298 | 0 | 42 | 42 | 958 | 3084 | 0.00 |
| **all** | 1000000 | 41 | 42 | 83 | 1000 | 7709 | 0.00 |

### Throughput

- median of 5 batches: **27.4 ns per command, 36.46M commands/s**
- fastest 27.4 ns, slowest 27.5 ns per command

checksum 16386025
