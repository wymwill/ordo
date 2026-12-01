# Price ladder: before and after

- change: each book side's `std::map<Price, Level>` replaced by a contiguous price ladder
  (array window indexed by price offset, occupancy bitmap, cached best slot, overflow map for
  far-away prices). Order queues (`std::list`) and the id index (`std::unordered_map`) unchanged.
- base: `aa361c5` (main). After: branch `price-ladder` on top of it.
- machine: Apple M5 Pro, clang 21.0.0 (clang-2100.1.1.101), Release
- flow: seed 1, 200000 warm-up + 1000000 measured commands; both builds produce checksum 16386025
- method: 11 runs of each binary, interleaved (base, ladder, base, ladder, ...) on the same machine
  in the same session

## Throughput (median of 5 batches per run, ns per command), all 11 runs sorted

| Build | fastest | median | slowest |
|---|---:|---:|---:|
| base (`std::map`) | 39.8 | 84.3 | 110.2 |
| price ladder | 37.9 | 64.2 | 82.2 |

```
base:   39.8 39.9 67.1 70.3 71.4 84.3 92.4 94.4 97.9 109.3 110.2
ladder: 37.9 47.8 61.4 61.4 61.6 61.8 64.2 68.5 70.4 70.8 82.2
```

The machine had other load during these runs (another application using about a quarter of a
core, load average 4-20), so run-to-run spread is large. The fastest runs are the cleanest
comparison: **39.8 -> 37.9 ns per command (-5%)**. The medians favour the ladder too but sit
inside the noise. Re-run on an idle machine before quoting a larger gain.

## Heap allocations per command (deterministic)

| Command | base | ladder |
|---|---:|---:|
| new order, rests | 1.65 | 1.61 |
| new order, trades | 0.06 | 0.04 |
| modify | 1.01 | 1.00 |
| all | 0.89 | 0.87 |

The ladder removes the map node allocated when a price level is created. The rest comes from the
`std::list` order nodes and the `std::unordered_map` id index.

## Fastest base run (full output)

- clock: steady_clock, resolution 41.9 ns, 12.9 ns per read. Per-command samples are multiples of the resolution and include one read; the batch throughput below is not affected
### Latency per command (ns)

| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |
|---|---:|---:|---:|---:|---:|---:|---:|
| new order, rests | 441546 | 41 | 42 | 83 | 167 | 17709 | 1.65 |
| new order, trades | 86449 | 42 | 125 | 375 | 708 | 19292 | 0.06 |
| cancel | 261625 | 41 | 42 | 42 | 167 | 17333 | 0.00 |
| modify | 159082 | 42 | 84 | 125 | 542 | 12375 | 1.01 |
| rejected | 51298 | 0 | 42 | 42 | 167 | 4791 | 0.00 |
| **all** | 1000000 | 41 | 42 | 125 | 583 | 19292 | 0.89 |

### Throughput

- median of 5 batches: **39.8 ns per command, 25.15M commands/s**
- fastest 39.4 ns, slowest 39.9 ns per command

checksum 16386025

## Fastest ladder run (full output)

- clock: steady_clock, resolution 41.7 ns, 12.6 ns per read. Per-command samples are multiples of the resolution and include one read; the batch throughput below is not affected
### Latency per command (ns)

| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |
|---|---:|---:|---:|---:|---:|---:|---:|
| new order, rests | 441546 | 41 | 42 | 42 | 792 | 14208 | 1.61 |
| new order, trades | 86449 | 42 | 84 | 375 | 834 | 7166 | 0.04 |
| cancel | 261625 | 41 | 42 | 42 | 833 | 5458 | 0.00 |
| modify | 159082 | 42 | 83 | 125 | 834 | 17041 | 1.00 |
| rejected | 51298 | 0 | 42 | 42 | 792 | 17333 | 0.00 |
| **all** | 1000000 | 41 | 42 | 125 | 833 | 17333 | 0.87 |

### Throughput

- median of 5 batches: **37.9 ns per command, 26.40M commands/s**
- fastest 37.4 ns, slowest 38.4 ns per command

checksum 16386025

