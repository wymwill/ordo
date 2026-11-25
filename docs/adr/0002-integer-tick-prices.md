# ADR 0002: Prices are signed 64-bit integer ticks

**Status:** accepted (M0)

## Context
Floating-point prices make equality and ordering unreliable (`0.1 + 0.2 != 0.3`), and a
book keyed by price must compare prices exactly.

## Decision
`lob::Price = std::int64_t` counting the instrument's minimum tick. Conversion to/from decimal
happens only at the edges (feed parsers, display). Quantities are `std::uint32_t`, order ids
`std::uint64_t`, timestamps `std::uint64_t` nanoseconds.

## Consequences
* Exact comparisons and hashing; a price ladder can index an array by `price - min_price` (M3).
* Plain aliases give no type safety (a `Qty` can be passed where a `Price` is expected).
  Revisit with strong types if that bites during M1.
* Each instrument needs a tick size to convert at the edges (LOBSTER uses price × 10000).
