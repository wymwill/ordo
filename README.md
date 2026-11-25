# lob: a low-latency exchange core in C++20

An order book and matching engine grown, milestone by milestone, into a small validated exchange:
correct matching → benchmarks → optimization → real-data proof → determinism and recovery →
risk → networking → threading.

## Build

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

CI uses `ci-debug` / `ci-release`, which are the same presets with warnings as errors.

Format before committing:

```bash
git ls-files '*.cpp' '*.hpp' | xargs clang-format -i
```

## Layout

| Path | Purpose |
|---|---|
| `src/core` | Vocabulary types (ticks, qty, ids, side); later memory pool, clock, latency histogram |
| `src/book` | Price levels, order storage, top-of-book and depth queries |
| `src/matching` | Order types, matching rules, trade and book-update events |
| `src/risk` | Pre-trade risk checks (M6) |
| `src/journal` | Append-only input journal and crash recovery (M5) |
| `src/protocol` | Our binary order-entry and market-data messages |
| `src/feed` | NASDAQ ITCH 5.0 and LOBSTER parsers (M4) |
| `src/net` | TCP order gateway, UDP multicast publisher (M7) |
| `apps/` | Executables: `exchange`, `replay`, `bench`, `book_viewer` |
| `tests/` | `unit/`, `randomized/` (differential), `golden/` (LOBSTER), `fuzz/` (libFuzzer) |
| `tools/` | Python and shell helpers only: data download, flow generation, plots |
| `benchmarks/results/` | Committed benchmark outputs |
| `docs/` | Architecture, ADRs, learning log, results |

See [docs/architecture.md](docs/architecture.md) for the dependency graph and threading model.

## Market data

Never committed. Fetch with `tools/download_data.sh` (into the git-ignored `data/`).
