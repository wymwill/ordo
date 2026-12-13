# SPSC ring buffer: throughput and round trip

- change: `lob::SpscRing<T>` (`src/core/spsc_ring.hpp`), a bounded lock-free single-producer
  single-consumer queue: power-of-two capacity, head and tail on separate 128-byte-aligned
  blocks, acquire/release on the indices, and a cached copy of the opposite index on each side.
- benchmark: `bench_spsc` (`apps/bench/spsc_main.cpp`) compares it with two rings that run the
  same code without the cached indices: `packed` (head and tail on one cache line) and `padded`
  (separate lines). The matching engine is not involved and not changed.
- built from the working tree on branch `spsc-ring` before commit, so the report says the base
  commit `8e87a68`.
- machine: Apple M5 Pro, clang 21.0.0 (clang-2100.1.1.101), Release. Threads are not pinned
  (macOS has no affinity API); both run at user-interactive QoS. Load average about 4 during the
  runs (other work on the machine).
- method: two full runs of `./build/ci-release/apps/bench_spsc` (Release flags plus `-Werror`)
  back to back, default options. Run 1 is reproduced in
  full below; run 2's medians are listed after it.

## Run 1

### Throughput

20000000 items through a 1024-slot ring, producer and consumer on two threads, median of 5 runs.

| Ring | Payload | ns/item | M items/s | range (ns/item) |
|---|---|---:|---:|---:|
| packed | 8 B | 73.93 | 13.5 | 73.04-75.48 |
| padded | 8 B | 71.21 | 14.0 | 70.83-72.86 |
| SpscRing | 8 B | 8.18 | 122.2 | 7.21-9.09 |
| packed | 64 B | 79.87 | 12.5 | 77.95-80.64 |
| padded | 64 B | 77.77 | 12.9 | 77.19-78.57 |
| SpscRing | 64 B | 53.02 | 18.9 | 52.69-57.72 |

### Round trip (ns)

1000000 round trips after 100000 warm-up, one message in flight. Each sample includes one clock read and is a multiple of the clock resolution.

| Ring | p50 | p90 | p99 | p99.9 | max |
|---|---:|---:|---:|---:|---:|
| packed | 209 | 250 | 291 | 375 | 17709 |
| padded | 209 | 250 | 292 | 375 | 85875 |
| SpscRing | 125 | 125 | 250 | 250 | 34042 |

sequence errors: 0

## Run 2 (medians)

| Ring | 8 B ns/item | 64 B ns/item | round trip p50 / p99 / p99.9 |
|---|---:|---:|---|
| packed | 74.61 | 79.47 | 209 / 291 / 375 |
| padded | 70.90 | 77.79 | 209 / 292 / 417 |
| SpscRing | 9.30 | 53.02 | 125 / 250 / 250 |

## Reading

- **The cached indices are the change that matters: 8.2-9.3 ns per 8-byte item against
  71-75 ns, about 8x.** Without them every push reads the consumer's line and every pop reads the
  producer's line, so each operation waits for a cache line from the other core. With them a
  side reloads the other index only when the ring looks full or empty.
- Padding alone moves little (74 -> 71 ns): with uncached indices both threads read each
  other's index on every call, so the line moves on every operation whether or not it is shared
  (true sharing dominates false sharing).
- 64-byte messages cost 53 ns each in SpscRing. The payload itself now has to cross cores: two
  messages per 128-byte line, so the rate is bounded by cache-to-cache line transfers rather than
  by the index protocol. Batching or a smaller message would be the next lever.
- Round trip with one message in flight: 125 ns p50 against 209 ns, so about 60 ns one way.
  Samples include one clock read (13.5 ns) and are multiples of the 41.7 ns clock tick. The
  maxima (12-86 us) are scheduler preemptions of unpinned threads.
