# Architecture

## Module dependency graph

Dependencies point one way only, from "knows about the network" down to "knows about nothing".
CMake enforces it at link level: a module links only the modules listed in `src/CMakeLists.txt`.

```
                    apps (exchange, replay, bench, book_viewer)
                                   │
                                  net            TCP gateway, UDP multicast
                                   │
                 ┌──────────── protocol          binary wire messages
                 │                 │
   risk      journal               │       feed  ITCH / LOBSTER parsers
     │           │                 │         │
     └───────────┴──── matching ───┘         │
                          │                  │
                         book ───────────────┘
                          │
                         core                types, pool, clock, histogram
```

| Module | Links | Why |
|---|---|---|
| core | — | Must be usable by everything, so depends on nothing |
| book | core | Stores orders by price; knows nothing about *how* orders cross |
| matching | book | Applies order-type rules to the book and emits events |
| risk | matching | Checks orders before they reach matching; needs order and position types |
| journal | matching | Records engine inputs so replay reproduces engine state exactly |
| protocol | matching | Encodes/decodes engine inputs and events as bytes |
| feed | book | Rebuilds *someone else's* book from their data; no matching needed |
| net | protocol | Moves protocol bytes over sockets |

Rule of thumb: if a lower module needs something from a higher one, the thing belongs lower,
or the dependency should be inverted with a callback/template parameter.

## Threading model (target for M8)

Single-threaded matching per instrument shard. No locks on the hot path.

```
 clients ──TCP──► [gateway thread] ──SPSC──► [matching thread] ──SPSC──► [publisher thread] ──UDP mcast──► market
                   parse, frame,              risk check,                 encode, sequence,
                   sequence check             journal append, match       send, snapshots
```

* **Gateway thread**: owns sockets, reassembles partial reads, validates framing and sequence
  numbers, turns bytes into engine commands.
* **Matching thread**: the only thread that touches a book. Determinism comes from this: the
  output is a pure function of the ordered input stream, which is what the journal records.
* **Publisher thread**: turns engine events into market-data packets.
* Threads talk through bounded lock-free single-producer/single-consumer ring buffers with
  cache-line-padded indices; each thread pinned to its own core on Linux.
* Scaling to many instruments (M6) = more matching threads, each owning a disjoint set of symbols.

Until M8 everything runs on one thread in the same order; the queues are introduced without
changing matching code.
