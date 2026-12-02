# Order pool and intrusive queues: before and after

- change: resting orders move from one `std::list` node each into a preallocated slot pool
  (32-bit indices, free list); each price level is an intrusive doubly linked FIFO through the
  slots' prev/next links. The id index maps id -> slot and draws its nodes from a
  `std::pmr::unsynchronized_pool_resource`, which recycles freed nodes.
- base: `9d7230f` (main). After: branch `order-pool` on top of it (built from the working tree
  before commit, so its report also says `9d7230f`).
- machine: Apple M5 Pro, clang 21.0.0 (clang-2100.1.1.101), Release
- flow: seed 1, 200000 warm-up + 1000000 measured commands; both builds produce checksum 16386025
- method: 11 runs of each binary, interleaved (base, pool, base, pool, ...) on the same machine
  in the same session

## Throughput (median of 5 batches per run, ns per command), all 11 runs sorted

| Build | fastest | median | slowest |
|---|---:|---:|---:|
| base (`std::list` + `std::unordered_map`) | 56.9 | 58.3 | 61.8 |
| order pool | 35.4 | 35.6 | 35.9 |

```
base:            56.9 57.2 57.2 57.8 58.1 58.3 58.5 59.8 59.8 60.2 61.8
pool:            35.4 35.4 35.5 35.6 35.6 35.6 35.7 35.8 35.9 35.9 35.9
```

The machine had background load (load average 3-5). The base's fastest run here (56.9 ns) is
slower than the 37.9 ns recorded for the same code on Nov 30, so compare the two builds within
this session: **56.9 -> 35.4 ns per command (-38%)**, with the pool's 11 runs inside 35.4-35.9.
Against the Nov 30 best of the base, the pool is still 7% faster.

## Heap allocations per command after warm-up (deterministic)

| Command | base | pool |
|---|---:|---:|
| new order, rests | 1.61 | 0.00 |
| new order, trades | 0.04 | 0.00 |
| modify | 1.00 | 0.00 |
| all | 0.87 | 0.00 |

`tests/alloc/allocation_test.cpp` (`test_allocations` in CTest) asserts exactly zero
allocations for the book under churn and for the engine on the same synthetic flow after warm-up.

## Fastest base run (full output)

- clock: steady_clock, resolution 41.9 ns, 19.3 ns per read. Per-command samples are multiples of the resolution and include one read; the batch throughput below is not affected

### Latency per command (ns)

| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |
|---|---:|---:|---:|---:|---:|---:|---:|
| new order, rests | 441546 | 42 | 42 | 84 | 1042 | 11208 | 1.61 |
| new order, trades | 86449 | 42 | 167 | 584 | 1167 | 4625 | 0.04 |
| cancel | 261625 | 42 | 83 | 84 | 1083 | 17333 | 0.00 |
| modify | 159082 | 42 | 125 | 167 | 1125 | 15375 | 1.00 |
| rejected | 51298 | 41 | 42 | 42 | 1041 | 3500 | 0.00 |
| **all** | 1000000 | 42 | 83 | 167 | 1083 | 17333 | 0.87 |

### Throughput

- median of 5 batches: **56.9 ns per command, 17.59M commands/s**
- fastest 56.7 ns, slowest 57.1 ns per command

checksum 16386025

## Fastest pool run (full output)

- clock: steady_clock, resolution 41.8 ns, 19.3 ns per read. Per-command samples are multiples of the resolution and include one read; the batch throughput below is not affected

### Latency per command (ns)

| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |
|---|---:|---:|---:|---:|---:|---:|---:|
| new order, rests | 441546 | 42 | 42 | 42 | 1208 | 13042 | 0.00 |
| new order, trades | 86449 | 42 | 84 | 416 | 1250 | 7250 | 0.00 |
| cancel | 261625 | 41 | 42 | 42 | 1209 | 17208 | 0.00 |
| modify | 159082 | 42 | 42 | 84 | 1250 | 6000 | 0.00 |
| rejected | 51298 | 41 | 42 | 42 | 1250 | 13583 | 0.00 |
| **all** | 1000000 | 42 | 42 | 84 | 1209 | 17208 | 0.00 |

### Throughput

- median of 5 batches: **35.4 ns per command, 28.27M commands/s**
- fastest 35.3 ns, slowest 35.4 ns per command

checksum 16386025
