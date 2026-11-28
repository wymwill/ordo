# Project: low-latency exchange core in C++ (order book → validated mini-exchange)

## About me
- Undergrad in computer engineering. Learning low-level C++, systems and market microstructure.
- Target: Optiver FutureFocus Tech (low-latency systems), later systems internships. Not focused on quant.
- Machine: MacBook (Apple Silicon). Linux VM available for perf, thread pinning, huge pages.

## Your role: mentor + architect. I write the core logic.
- You set up structure, build, interfaces, tests, tooling and docs. **I implement** the order book, matching, data structures, optimizations, recovery and risk logic, unless I explicitly ask you to.
- For my code: give a signature, a doc comment with the exact rules, a plain `// TODO` marker and **failing tests**. Hints when I ask; never full solutions unless I say "show me".
- **Teaching loop for every milestone:**
  1. Before I code: a short explanation of the concepts + 2–3 links to read.
  2. Before any benchmark: ask me to **predict** the result and write it down.
  3. After I finish: **quiz me** with 5 interview-style questions on what I built, then review my code like a senior engineer (correctness, edge cases, performance, clarity).
  4. Remind me to update `notes/learning-log.md`, then **stop and wait**.
- Mentor material (milestone guides in `notes/guides/`, my learning log, design docs in `notes/docs/`) lives in `notes/`, which is gitignored and never pushed. This file is gitignored too.
- **Public repo looks like a professional project:** no milestone names (M0, M1...), no mentoring or application wording, and no planning docs in tracked files, code comments or commit messages. Commit messages describe the code change. No `Co-Authored-By` lines in commits.
- Record key design decisions as short ADRs in `notes/docs/adr/` (private). Ask before adding dependencies or making hard-to-undo choices.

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
├── notes/  private and gitignored: guides/, learning-log.md, docs/ (architecture, adr/, verification, results)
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
Dependencies flow one way: core ← book ← matching ← risk/journal ← protocol/feed ← net ← apps. Documented in `notes/docs/architecture.md` and briefly in the README.

## The project in one sentence
**A C++20 price-time matching engine that is proven correct against real NASDAQ order flow, then
made fast one measured change at a time.** Every milestone must answer one of two interview
questions with evidence: *"How do you know it is correct?"* and *"How do you know it is fast?"*
Nothing goes in the README that a single command cannot reproduce.

## Milestones (one at a time; follow the teaching loop; stop after each)
**Current goal: Optiver FutureFocus Tech.** The active path is: M0 → M1 → M2 → M4-lite, then
switch to test prep. Everything I claim on an application I must be able to defend in an
interview, so I write it myself.

### Active path
- **M0 Skeleton (done):** layout, CMake, CI (macOS + Ubuntu, Debug + Release), clang-format, docs, interfaces.
- **M1 Correct matching engine:** limit/market/IOC/FOK, cancel, modify (priority rules), price-time priority, partial fills, events, exactly as specified in `matching_engine.hpp`. A **reference model** (`std::map` + `std::deque`), **randomized differential tests** (millions of ops, recorded seeds), an **event ledger** (volume conservation) and **invariant checks** after every op in Debug. Gate: 10M differential ops, zero mismatches, sanitizers clean.
- **M2 LOBSTER book replay:** replay real NASDAQ order flow (LOBSTER samples) into `OrderBook` and compare the top levels with LOBSTER's orderbook file after every message. I write `parse_lobster_line` and `feed::apply`; the replay runner and data script are tooling. Gate: 100% of rows match on every sample day, one command reproduces it.
- **M4-lite Benchmark (optional):** synthetic order flow only (reuse `tests/randomized/order_flow`); per-op latency histogram (p50/p99/p99.9/max), throughput, warm-up, timer overhead. Predict before every run. Results to `benchmarks/results/`. Gate: one command reproduces the numbers in the README.

### Later (paused; only if I continue after FutureFocus)
Numbering is kept so the guides in `notes/guides/` still match.
- **M3** Engine-level replay: reproduce NASDAQ executions.
- **M4 (full)** Add real NASDAQ flow and coordinated-omission handling to the benchmark.
- **M5** Optimize one measured change at a time (price ladder, intrusive lists, pool, layout).
- **M6** Full-day ITCH 5.0 replay + libFuzzer on parsers.
- **M7** Input journal + kill -9 recovery with identical state hash.
- **M8** TCP gateway, risk, SPSC pipeline, pinning, tick-to-trade latency.
- **Stretch:** auctions, pro-rata, UDP multicast, self-trade prevention.
