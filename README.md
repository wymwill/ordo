# Ordo

*ordo* (Latin): order, rank, sequence. Every order book is a ranking, and price-time priority
decides who is first in line.

Ordo is a single-threaded C++20 price-time matching engine, proven against real NASDAQ order
flow. Correctness is proven three ways: a differential test against a reference model, invariants checked after every operation, and an
exact replay of real NASDAQ order books. Then it is made fast one measured change at a time.

> **Status:** M0 done (skeleton and interfaces). M1 (correct matching engine) in progress.

## Results

| Claim | Evidence | Status |
|---|---|---|
| Matches the spec on random order flow | 10M differential ops vs reference model, 0 mismatches | pending (M1) |
| Rebuilds NASDAQ's book exactly | top-10 levels equal LOBSTER after every message | pending (M2) |
| Reproduces NASDAQ's trades | every visible execution reproduced from real order flow | pending (M3) |
| Latency | p50 / p99 / p99.9 per op on synthetic order flow | pending (M4-lite) |
| Optimizations | before/after table per change | pending (M5) |

Every row links to a command that reproduces it. See [docs/verification.md](docs/verification.md).

## What works / not claimed

* **Works:** build, CI, interfaces and specification.
* **Not claimed:** anything in the table above that is not yet marked done. This is a learning
  project, not a production venue.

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

Long differential run (any seed reproduces exactly):

```bash
./build/release/tests/test_differential --seed 1 --seeds 10 --ops 1000000
```

## Roadmap

| Phase | Milestone | Proves |
|---|---|---|
| A: correct | M1 matching engine + differential tests | engine follows the spec |
|  | M2 LOBSTER book replay | book bookkeeping equals NASDAQ's |
|  | M3 LOBSTER engine replay | matching equals NASDAQ's |
| B: fast | M4 benchmark harness | honest latency numbers |
|  | M5 optimizations | each change measured, gates still green |
|  | M6 ITCH full day | it scales to a real day |
| C: service | M7 journal + recovery | deterministic, crash safe |
|  | M8 gateway, risk, threads | tick-to-trade latency |

## Layout

| Path | Purpose |
|---|---|
| `src/core` | Vocabulary types (ticks, qty, ids, side), clock |
| `src/book` | Price levels, order storage, top-of-book and depth queries |
| `src/matching` | Commands, events, matching rules |
| `src/risk` | Pre-trade risk checks |
| `src/journal` | Append-only input journal and recovery |
| `src/protocol` | Binary order-entry messages |
| `src/feed` | NASDAQ ITCH 5.0 and LOBSTER parsers |
| `src/net` | TCP gateway, UDP publisher |
| `apps/` | `exchange`, `replay`, `bench`, `book_viewer` |
| `tests/` | `unit/`, `randomized/` (differential), `support/` (ledger, printing), `golden/`, `fuzz/` |
| `docs/` | Architecture, ADRs, verification, results |

## Market data

Never committed. Fetch with `tools/download_data.sh` (into the git-ignored `data/`).
