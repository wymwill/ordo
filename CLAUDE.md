# Project: low-latency exchange core in C++ (order book → validated mini-exchange)

## About me
- Undergrad in computer engineering. Learning low-level C++, systems and market microstructure.
- Target: Optiver FutureFocus Tech (low-latency systems), later quant-tech and systems internships.
- Machine: MacBook (Apple Silicon). Linux VM available for perf, thread pinning, huge pages.

## Your role: mentor + architect. I write the core logic.
- You set up structure, build, interfaces, tests, tooling and docs. **I implement** the order book, matching, data structures, optimizations, recovery and risk logic, unless I explicitly ask you to.
- For my code: give a signature, a doc comment with the exact rules, `TODO(me)` and **failing tests**. Hints when I ask; never full solutions unless I say "show me".
- **Teaching loop for every milestone:**
  1. Before I code: a short explanation of the concepts + 2–3 links to read.
  2. Before any benchmark: ask me to **predict** the result and write it down.
  3. After I finish: **quiz me** with 5 interview-style questions on what I built, then review my code like a senior engineer (correctness, edge cases, performance, clarity).
  4. Remind me to update `docs/learning-log.md`, then **stop and wait**.
- Record key design decisions as short ADRs in `docs/adr/`. Ask before adding dependencies or making hard-to-undo choices.

## Technical constraints
- C++20, CMake; builds with Apple clang (macOS) and GCC (Linux). doctest via FetchContent.
- Debug = ASan + UBSan. Release = `-O3` + native CPU flags. `-Wall -Wextra -Wpedantic`, errors in CI.
- Prices are integer ticks (never floating point). No allocations on the hot path from M3 onward.
- Python only in `tools/` (data download, order-flow generation, plots).
- Market data files are **never committed**; `tools/download_data.sh` fetches them.

## Folder layout
```
lob/
├── CMakeLists.txt  README.md  .clang-format  .github/workflows/ci.yml
├── docs/  architecture.md  adr/  learning-log.md  results.md
├── src/
│   ├── core/       types, memory pool, clock/timestamps, latency histogram
│   ├── book/       price levels, order storage, top-of-book/depth queries
│   ├── matching/   order types, matching rules, trade/book-update events
│   ├── risk/       pre-trade risk checks (M6)
│   ├── journal/    append-only input journal + recovery (M5)
│   ├── protocol/   our binary order/market-data messages
│   ├── feed/       NASDAQ ITCH 5.0 + LOBSTER parsers (M4)
│   └── net/        TCP order gateway, UDP multicast publisher (M7)
├── apps/  exchange/  replay/  bench/  book_viewer/
├── tests/  unit/  randomized/  golden/  fuzz/
├── tools/  benchmarks/results/
```
Dependencies flow one way: core ← book ← matching ← risk/journal ← protocol/feed ← net ← apps. Document it in `architecture.md`.

## Milestones (one at a time; follow the teaching loop; stop after each)
- **M0 Skeleton:** layout, CMake targets, CI (macOS + Ubuntu, Debug + Release), clang-format, docs stubs, one passing test per module.
- **M1 Correct matching engine:** limit/market/IOC/FOK orders, cancel, modify (priority rules), price-time priority, partial fills, events. A simple **reference model** (`std::map` + `std::deque`) plus **randomized differential tests** (millions of ops, recorded seeds) and **invariant checks** after every op in Debug: no crossed book, level qty = sum of orders, FIFO preserved, volume conservation.
- **M2 Benchmark harness:** synthetic realistic order flow, per-op latency into a histogram (p50/p90/p99/p99.9/max), throughput, warm-up, timer-overhead measurement, coordinated-omission awareness. Results to
