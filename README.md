# Ordo

Ordo is a price-time priority matching engine in C++20. It maintains a limit order book for one
instrument and matches incoming orders against it: limit, market, IOC and fill-or-kill orders,
cancels, and modifies with standard queue-priority rules. Prices are integer ticks. The engine
is deterministic: the same sequence of commands always produces the same sequence of events.

> **Status:** under active development. The order book and matching engine are implemented,
> verified against an independent reference model and against real NASDAQ order flow, and
> benchmarked. Hot-path optimizations are next. Nothing is claimed until it is marked done.

## Verification

| Check | What it shows | Status |
|---|---|---|
| Differential test | engine and an independent reference model agree on every event and the full book after every command: 10M random commands (10 seeds × 1M), 1.78M trades, 0 mismatches | **done** |
| Event ledger and invariants | volume is conserved, every trade is legal and the book is internally consistent, checked after every one of those 10M commands | **done** |
| NASDAQ book replay | all 10 levels of both sides equal NASDAQ's after every message: **2,110,860 messages, 100% match** across AAPL, AMZN, GOOG, INTC and MSFT (LOBSTER, 21 June 2012) | **done** |
| Latency benchmark | per-command latency and throughput on 1M synthetic commands: **65 ns per command (15.4M/s), p99 209 ns** | **done** (baseline) |
| Lock-free SPSC ring | two-thread stress tests: 4.2M messages arrive whole, in order, none lost or duplicated, at capacities 1, 64 and 4096; clean under ThreadSanitizer | **done** |
| Threaded exchange | end to end over loopback sockets: orders in over TCP come out as sequenced trade and level-update datagrams; a 1,000-order burst through 64-slot rings arrives complete and in order; clean under ThreadSanitizer | **done** |
| ITCH 5.0 parser | hand-encoded messages of all 23 types in NASDAQ's specification; every possible truncation of each is rejected without reading past the buffer (AddressSanitizer) | **done** |
| Pre-trade risk checks | order size, worst-case position and price band, each tested at and one step past its limit, including extreme prices that would overflow a naive check | **done** (not yet wired into the exchange) |

## Design

```
Command ──► MatchingEngine ──► Event
                │ owns
                ▼
            OrderBook
```

* **Commands in, events out.** New, cancel and modify commands go in; trades, book updates and
  rejects come out through a sink, a template parameter of the engine (or the virtual
  `EventSink` interface where flexibility matters more than speed). No clocks or randomness
  inside the engine, so any run can be replayed exactly.
* **The book is storage, not policy.** `OrderBook` stores resting orders and answers best price,
  queue front and depth. Only the engine decides what trades, which lets the feed replay reuse
  the same book to rebuild another venue's state.
* **One-way dependencies,** enforced by CMake: `core ← book ← matching ← risk / journal /
  protocol ← net ← exchange`, with `feed` depending only on `book`.

The exchange process runs each stage on its own thread, joined by lock-free SPSC rings:

```
TCP clients ──► gateway thread ──SPSC──► matching thread ──SPSC──► publisher thread ──► UDP
                (poll, decode,           (engine.apply)            (encode, send trades
                 sequence check)                                    and level updates)
```

Each thread owns its stage outright (sockets, engine, publisher), so the rings are the only
shared state and nothing on the path takes a lock. A full ring makes the stage before it wait,
which reaches clients as TCP flow control. Threads can be pinned to cores on Linux.

## Build and test

Requires CMake ≥ 3.25 and a C++20 compiler (Apple clang on macOS, GCC on Linux).

```bash
cmake --preset debug          # ASan + UBSan
cmake --build --preset debug
ctest --preset debug
```

```bash
cmake --preset release        # -O3, native CPU tuning
cmake --build --preset release
```

Differential run behind the verification table (any seed reproduces exactly):

```bash
./build/release/tests/test_differential --seed 1 --seeds 10 --ops 1000000
```

Last run: `PASS`, 129 s on an Apple M5 Pro with Apple clang 21 (Release).

Concurrency tests under ThreadSanitizer (instead of ASan, which it cannot be combined with):

```bash
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan
```

## Performance

Baseline on an Apple M5 Pro (Apple clang 21, Release), 1M synthetic commands after 200k
warm-up, single thread. Full output: [benchmarks/results](benchmarks/results).

| Command | Share | p50 | p90 | p99 | p99.9 | Heap allocs |
|---|---:|---:|---:|---:|---:|---:|
| New order, rests | 44% | 42 ns | 83 ns | 125 ns | 1.2 µs | 1.65 |
| New order, trades | 9% | 83 ns | 208 ns | 667 ns | 1.3 µs | 0.06 |
| Cancel | 26% | 42 ns | 83 ns | 84 ns | 1.3 µs | 0 |
| Modify | 16% | 83 ns | 125 ns | 209 ns | 1.3 µs | 1.01 |
| **All** | 100% | **42 ns** | **84 ns** | **209 ns** | **1.25 µs** | **0.89** |

**Throughput: 65 ns per command, 15.4M commands/s** (median of 5 batches; two runs agree within 2%).

```bash
./build/release/apps/bench --out benchmarks/results/run.md
```

* The macOS clock ticks every ~42 ns (24 MHz), so per-command percentiles are multiples of it and
  include one clock read (~21 ns). The throughput figure is a batch timing and is unaffected.
* The p99.9 of about 1.2 µs is the same for every command type, which points at the OS (interrupts,
  scheduling) rather than the engine. macOS cannot pin threads; Linux numbers on an isolated
  core are planned.
* This measures service time of a single-threaded engine called in a loop: there is no queue, so
  coordinated omission does not apply.
* Heap allocations in this baseline came from the node-based containers (`std::map`,
  `std::list`, `std::unordered_map`). After the changes below the engine makes **zero heap
  allocations per command after warm-up**, checked by `ctest --preset release -R test_allocations`.

### Before / after

Each change is measured against its base on the same machine, binaries run interleaved.
Throughput is ns per command (fastest of 11 runs; the median is in the results file).

| Change | Before | After | Allocs/op | Results |
|---|---:|---:|---:|---|
| Price ladder replaces `std::map` levels | 39.8 ns | 37.9 ns | 0.89 → 0.87 | [2026-11-30](benchmarks/results/2026-11-30-price-ladder-apple-m5-pro.md) |
| Order pool + intrusive level queues | 56.9 ns | 35.4 ns | 0.87 → 0 | [2026-12-02](benchmarks/results/2026-12-02-order-pool-apple-m5-pro.md) |
| Open-addressing id index | 35.1 ns | 33.2 ns | 0 → 0 | [2026-12-04](benchmarks/results/2026-12-04-flat-index-apple-m5-pro.md) |
| Event sink as a template parameter (no virtual call) | 33.2 ns | 27.4 ns | 0 → 0 | [2026-12-04](benchmarks/results/2026-12-04-flat-index-apple-m5-pro.md) |

The price ladder keeps each side's levels in a contiguous array indexed by price offset, with an
occupancy bitmap to find the next level and an ordered overflow for far-away quotes. The flow
here uses about 17 price levels per side, so the `std::map` it replaces was already shallow and
cache-resident: the gain is small (about 5%), and the runs were taken on a machine with
background load.

The order pool keeps every resting order in a preallocated slab of slots addressed by 32-bit
index, and each price level chains its orders through prev/next links in the slots (an intrusive
FIFO), so adding, filling and cancelling an order touch no allocator. The id index recycles its
nodes through a pool resource. Both builds ran in the same loaded session, in which the base was
slower than on Nov 30; within the session the pool is 38% faster and its 11 runs stay within
35.4-35.9 ns.

The id index (order id to pool slot) is now one flat open-addressing table: linear probing over
a power-of-two array kept at most half full, with backward-shift deletion so churn leaves no
tombstones. A lookup is a multiply, a shift and usually one cache line, instead of a bucket array
plus a node. The engine is a template over its event sink, `BasicMatchingEngine<Sink>`: with a
concrete sink each event is an inlined call that receives the concrete event struct, so there is
no virtual call and no `std::variant` built per event. `MatchingEngine` remains as the
virtual-`EventSink` instance for tests and tools. Runs interleaved in one session, medians agree
with the fastest runs (35.4 → 33.4 → 27.5 ns); the second step is reproducible from one binary:

```bash
./build/release/apps/bench --virtual-sink   # same engine, events through the EventSink interface
```

### Tick-to-trade

The whole exchange over loopback sockets: a client sends a crossing order over TCP and waits for
the Trade datagram it causes, through the gateway, matching and publisher threads. One order in
flight at a time, 100k samples after 10k warm-up. The socket baseline is the same client against
one thread that reads each message from TCP and immediately sends a datagram: the cost of the
kernel path alone.

| Path (Apple M5 Pro, three runs) | p50 | p90 | p99 | p99.9 |
|---|---:|---:|---:|---:|
| Socket baseline: TCP read → UDP send, one thread | 18.5 µs | 19.2-19.4 µs | 23-39 µs | 38-66 µs |
| **Exchange: gateway → matching → publisher** | **18.3-19.5 µs** | 23-33 µs | 42-62 µs | 70-119 µs |

```bash
./build/release/apps/bench_tick_to_trade --out benchmarks/results/tick-to-trade.md
```

* At the median the exchange is within 1 µs of the bare socket path: on macOS the loopback TCP
  and UDP stacks take nearly all of the 18 µs, and the engine itself takes about 27 ns per
  command (see Performance above).
* The tail is wider because three spinning threads must each hold a core and macOS cannot pin
  them; runs were taken with a load average of about 3. `--cpus G,M,P` pins on Linux, where
  isolated cores and kernel-bypass networking would be the next steps. Full output:
  [2026-12-16](benchmarks/results/2026-12-16-tick-to-trade-apple-m5-pro.md).

### SPSC ring buffer

`SpscRing<T>` (`src/core/spsc_ring.hpp`) is a bounded lock-free queue that hands messages from
one thread to another. Head and tail live on separate 128-byte blocks, and each
side keeps a cached copy of the other's index, reloading it only when the ring looks full or
empty. The benchmark runs the same code with and without those choices, two threads, 20M items
through 1024 slots (median of 5 runs), and 1M round trips with one message in flight:

| Ring | 8 B items | 64 B items | Round trip p50 | p99 | p99.9 |
|---|---:|---:|---:|---:|---:|
| head and tail on one line, no cached index | 73.9 ns | 79.9 ns | 209 ns | 291 ns | 375 ns |
| separate lines, no cached index | 71.2 ns | 77.8 ns | 209 ns | 292 ns | 375 ns |
| **`SpscRing`: separate lines + cached index** | **8.2 ns** | **53.0 ns** | **125 ns** | **250 ns** | **250 ns** |

```bash
./build/release/apps/bench_spsc --out benchmarks/results/spsc.md
```

* The cached index is what pays (about 8x): without it every operation reads the other core's
  index line. Padding alone gains little because that line is truly shared, not falsely.
* 64-byte messages are bounded by moving the payload lines between cores (two per 128-byte line).
* Threads are not pinned on macOS. Round-trip samples include one clock read and are multiples of
  the 41.7 ns tick; one way is about half. Full output and a second run:
  [2026-12-12](benchmarks/results/2026-12-12-spsc-ring-apple-m5-pro.md).

### ITCH parser

`parse_itch_message` decodes NASDAQ's binary TotalView-ITCH 5.0 messages into book changes: one
table lookup for the type's length, then big-endian loads at fixed offsets, with no allocation.
Measured on a synthetic stream of 5M length-prefixed messages (154.5 MB, seed 1), single thread,
Apple M5 Pro, median of 11 passes:

| Pass | ns/message | Messages/s | GB/s |
|---|---:|---:|---:|
| framing only: walk the length prefixes | 2.7 | 369M | 11.4 |
| **parse** | **9.7** | **103M** | **3.2** |
| parse + apply to an order book | 27.2 | 36.8M | 1.1 |

```bash
./build/release/apps/bench_itch --out benchmarks/results/itch.md
```

The stream is generated in memory (40% adds, 40% deletes, 10% replaces, one instrument), so this is
decoding speed, not a replay of a real NASDAQ day. Full output and a second run:
[2026-12-18](benchmarks/results/2026-12-18-itch-risk-apple-m5-pro.md).

### Pre-trade risk check

`RiskChecker` costs about **3 ns per order**, or 4 ns including the position update after a fill,
with 4 or 1,000 clients and no allocations. This is a batch average over 652k orders, reported by
`bench` in its own section; the engine timings above do not include it.

## NASDAQ replay

Market data is never committed. LOBSTER sample files require a request on lobsterdata.com.
Download a sample zip, then unpack and check it into the git-ignored `data/`:

```bash
tools/download_data.sh ~/Downloads/LOBSTER_SampleFile_AMZN_2012-06-21_10.zip
```

How the replay handles what the data does not show:

* **Orders from before the file.** A file starts at the open with orders already resting. They are
  seeded from the first orderbook row, one placeholder per level, and messages that name them
  reduce that placeholder.
* **Depth beyond 10 levels.** LOBSTER's message file only contains events inside the requested
  10 levels. When a level rises into view from beyond them, only that level is reset to the
  snapshot, and every reset is counted (42,855 over the five days). Levels that were already
  visible are never adjusted, so every comparison of them is a real check.

Replay one day, or every day in `data/lobster/`:

```bash
./build/release/apps/replay data/lobster/AMZN_2012-06-21_34200000_57600000_message_10.csv \
                            data/lobster/AMZN_2012-06-21_34200000_57600000_orderbook_10.csv
ctest --preset release -R golden_lobster
```

Print the depth ladder after any number of messages, or of a book built from generated flow:

```bash
./build/release/apps/book_viewer --lobster data/lobster/AMZN_2012-06-21_34200000_57600000_message_10.csv \
                                 data/lobster/AMZN_2012-06-21_34200000_57600000_orderbook_10.csv --rows 50000
./build/release/apps/book_viewer --generate --seed 1 --ops 100000
```

## Layout

| Path | Purpose |
|---|---|
| `src/core` | Vocabulary types (ticks, quantities, ids, side), clock, lock-free SPSC ring |
| `src/book` | Price levels, order storage, top-of-book and depth queries |
| `src/matching` | Commands, events, matching rules |
| `src/feed` | LOBSTER and NASDAQ ITCH 5.0 parsers, replay into an order book |
| `src/protocol` | Binary order-entry and market-data messages: fixed-size little-endian codecs with partial-read and malformed-input handling |
| `src/net` | Non-blocking TCP order gateway (kqueue on macOS, epoll on Linux) and UDP multicast publisher |
| `src/exchange` | Gateway, matching and publisher threads joined by SPSC rings; thread pinning |
| `src/risk` | Pre-trade checks: order size, position limit, price band (not yet called by the exchange) |
| `src/journal` | Interface for an input journal (not implemented) |
| `apps/` | `exchange`, `replay`, `book_viewer` (depth ladder of a generated or replayed book), `bench` (engine, risk check), `bench_spsc` (SPSC ring), `bench_itch` (ITCH parser), `bench_tick_to_trade` |
| `tests/` | `unit/`, `randomized/` (differential), `support/` (ledger, printing), `golden/`, `fuzz/` |
| `tools/` | Data preparation scripts |
