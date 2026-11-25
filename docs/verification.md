# Verification

How we know the engine is correct. Each gate is a command anyone can run; a gate is "passed"
only with the output recorded here (commit, machine, date).

## M1: the engine follows its specification

The specification is the doc comment of `MatchingEngine` in `src/matching/matching_engine.hpp`.

| Check | How | Where |
|---|---|---|
| Hand-written scenarios | one test per rule, exact expected event sequence | `tests/unit/matching_test.cpp`, `book_test.cpp` |
| Differential | same random commands into engine and reference model; events and full depth must be identical after every op | `tests/randomized/differential_main.cpp` |
| Event ledger | from the events alone, track each order's open qty; it must equal what the book holds, and every accepted share ends traded, cancelled or resting (volume conservation) | `tests/support/ledger.hpp` |
| Public invariants | not crossed, levels strictly ordered, no empty levels, front() is at best price, LevelUpdates agree with depth | `tests/support/ledger.hpp` |
| Internal invariants | `OrderBook::check_invariants()` (level qty = sum of orders, FIFO, id index consistent), asserted after every command in Debug | `src/book/order_book.hpp` |
| Regression seeds | every seed that ever failed is replayed forever | `tests/randomized/regression_seeds.txt` |

**Gate:** `test_differential --seeds 10 --ops 1000000` in Release and the full `ctest` in Debug
(ASan + UBSan) both pass. Status: **pending**.

## M2: the book equals NASDAQ's (pending)
## M3: the trades equal NASDAQ's (pending)
