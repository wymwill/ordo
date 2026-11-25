# ADR 0004: One focus, proven correct against real NASDAQ data before optimizing

**Status:** accepted (after M0)

## Context
Exchange-engine portfolio projects are common, and many list targets or self-reported numbers
nobody can check. Interviewers (low-latency trading firms especially) pick one project and dig
into it: "how do you know it is correct?" and "how do you know it is fast?"

## Decision
* The project is one thing: a price-time matching engine proven against real NASDAQ order flow.
* Correctness comes first and uses real data early: LOBSTER book replay (M2) and engine replay
  that reproduces NASDAQ's executions (M3) happen BEFORE benchmarking and optimization.
* Benchmarks (M4) and optimizations (M5) run on real NASDAQ flow, and every optimization must
  keep the M1 to M3 gates green.
* Networking, risk and threading are grouped as a later "service" phase (M7, M8). UDP market
  data, auctions and other matching algorithms are stretch goals.
* The README shows only measured, reproducible results, plus an explicit "not claimed" list.

## Consequences
* Fewer features than many similar projects, but each claim has evidence behind it.
* The LOBSTER parser moves from late in the plan to right after M1.
