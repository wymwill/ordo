# Ordo

*ordo* (Latin): order, rank, sequence. Every order book is a ranking, and price-time priority
decides who is first in line.

Ordo is a price-time priority matching engine in C++20. It maintains a limit order book for one
instrument and matches incoming orders against it: limit, market, IOC and fill-or-kill orders,
cancels, and modifies with standard queue-priority rules. Prices are integer ticks. The engine
is deterministic: the same sequence of commands always produces the same sequence of events.

> **Status:** under active development. The order book and matching engine are implemented
> and verified against an independent reference model. NASDAQ replay and benchmarks are in
> progress. Nothing is claimed until it is marked done.

## Verification

| Check | What it shows | Status |
|---|---|---|
| Differential test | engine and an independent reference model agree on every event and the full book after every command: 10M random commands (10 seeds × 1M), 1.78M trades, 0 mismatches | **done** |
| Event ledger and invariants | volume is conserved, every trade is legal and the book is internally consistent, checked after every one of those 10M commands | **done** |
| NASDAQ book replay | after every message of a real NASDAQ order flow sample (LOBSTER), the top levels of the book equal NASDAQ's | in progress |
| Latency benchmark | p50 / p99 / p99.9 / max per operation and throughput, on synthetic order flow | planned |

## Design

```
Command ──► MatchingEngine ──► Event
                │ owns
                ▼
            OrderBook
```

* **Commands in, events out.** New, cancel and modify commands go in; trades, book updates and
  rejects come out through an `EventSink`. No clocks or randomness inside the engine, so any
  run can be replayed exactly.
* **The book is storage, not policy.** `OrderBook` stores resting orders and answers best price,
  queue front and depth. Only the engine decides what trades, which lets the feed replay reuse
  the same book to rebuild another venue's state.
* **One-way dependencies,** enforced by CMake: `core ← book ← matching ← risk / journal /
  protocol ← net`, with `feed` depending only on `book`.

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

## NASDAQ replay

Market data is never committed. LOBSTER sample files require a request on lobsterdata.com.
Download a sample zip, then unpack and check it into the git-ignored `data/`:

```bash
tools/download_data.sh ~/Downloads/LOBSTER_SampleFile_AMZN_2012-06-21_10.zip
```

Replay one day, or every day in `data/lobster/`:

```bash
./build/release/apps/replay data/lobster/AMZN_2012-06-21_34200000_57600000_message_10.csv \
                            data/lobster/AMZN_2012-06-21_34200000_57600000_orderbook_10.csv
ctest --preset release -R golden_lobster
```

## Layout

| Path | Purpose |
|---|---|
| `src/core` | Vocabulary types (ticks, quantities, ids, side), clock |
| `src/book` | Price levels, order storage, top-of-book and depth queries |
| `src/matching` | Commands, events, matching rules |
| `src/feed` | LOBSTER parser and replay into an order book |
| `src/risk`, `src/journal`, `src/protocol`, `src/net` | Interfaces for pre-trade risk, an input journal, a binary protocol and networking (not implemented) |
| `apps/` | `replay`, plus `exchange`, `bench`, `book_viewer` (not implemented) |
| `tests/` | `unit/`, `randomized/` (differential), `support/` (ledger, printing), `golden/`, `fuzz/` |
| `tools/` | Data preparation scripts |
