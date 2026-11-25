# Architecture

## The one idea

Everything that changes exchange state is a **Command**; everything the exchange says is an
**Event**. The matching engine is a function from an ordered stream of Commands to an ordered
stream of Events, with an OrderBook as its private state.

```
Command ──► MatchingEngine ──► Event
              │  owns
              ▼
          OrderBook
```

Every later milestone hangs off that shape:

* **M1 testing:** feed the same Commands to the engine and to a reference model, compare Events.
* **M2 benchmarking:** time each `apply(Command)`.
* **M5 recovery:** journal the Commands; replaying them rebuilds the same book and the same Events.
* **M6 risk:** a filter on Commands before the engine.
* **M7 networking:** bytes ↔ Commands on the way in, Events → bytes on the way out.
* **M8 threading:** put queues between those stages.

## Modules

| Module | Key types (header) | Responsibility | Links |
|---|---|---|---|
| core | `Price Qty OrderId ClientId SeqNum Timestamp Side` (`types.hpp`), `now_ns()` (`clock.hpp`) | Vocabulary shared by everyone. Later: memory pool, latency histogram | — |
| book | `OrderBook`, `RestingOrder`, `LevelView` (`order_book.hpp`) | Store resting orders by side/price/time; answer best price, front of queue and depth. **Never decides matching.** | core |
| matching | `Command` (`commands.hpp`), `Event`, `EventSink` (`events.hpp`), `MatchingEngine` (`matching_engine.hpp`) | Validate, match under price-time priority, emit Events. Only writer of its book. | book |
| risk | `RiskChecker`, `RiskLimits` (`risk_checker.hpp`) | Accept/reject a `NewOrder` before the engine sees it | matching |
| journal | `JournalWriter`, `JournalReader` (`journal.hpp`) | Durable append-only log of Commands, replay after crash | matching |
| protocol | wire structs (`messages.hpp`), `encode`/`decode` (`codec.hpp`) | Bytes ↔ Commands; fixed-size little-endian messages | matching |
| feed | `FeedEvent`, `apply()` (`feed_event.hpp`), `parse_lobster_line` (`lobster.hpp`), `parse_itch_message` (`itch.hpp`) | Turn another venue's data into book changes and apply them to an `OrderBook` | book |
| net | `TcpGateway`, `CommandSink` (`tcp_gateway.hpp`), `UdpPublisher` (`udp_publisher.hpp`) | Sockets: framing, partial reads, sequence numbers, multicast | protocol |

## Dependency graph

Arrows point at what a module depends on. CMake enforces it: each library in
`src/CMakeLists.txt` links only the modules beneath it.

```
           apps
            │
           net
            │
         protocol      risk      journal          feed
            │           │          │                │
            └───────────┴──── matching              │
                                  │                 │
                                 book ◄─────────────┘
                                  │
                                 core
```

`feed` depends on `book`, not `matching`: a feed describes the book of a venue that has
already done its own matching, so we only replay the book changes.

If a lower module ever needs something from a higher one, either the thing belongs lower, or
the lower module should take an interface it can call back through (like `EventSink`).

## Two paths through the system

**Live exchange (M7/M8)**

```
client ─TCP─► TcpGateway ─decode─► Command ─► RiskChecker ─► JournalWriter ─► MatchingEngine
                                                                                  │ Event
                                                          client ◄─UDP─ UdpPublisher ◄─ encode
```

**Replay and validation (M4)**

```
LOBSTER/ITCH file ─parse─► FeedEvent ─apply─► OrderBook ─depth()─► compare with golden top-10
```

## Threading model (target for M8)

Single-threaded matching per instrument shard. No locks on the hot path.

```
 clients ──TCP──► [gateway thread] ──SPSC──► [matching thread] ──SPSC──► [publisher thread] ──UDP──► market
                   decode, framing,           risk, journal,              encode, sequence,
                   sequence check             match                       send, snapshots
```

* **Gateway thread:** owns the sockets, reassembles partial reads, turns bytes into Commands.
* **Matching thread:** the only thread that touches a book, which is what makes it deterministic.
* **Publisher thread:** turns Events into market-data datagrams.
* The threads talk through bounded lock-free single-producer/single-consumer (SPSC) ring
  buffers. Each buffer's indices are padded to separate cache lines, and each thread is pinned
  to its own core on Linux.
* **More instruments (M6):** add more matching threads, each owning its own set of symbols.

Until M8 the same stages run in order on one thread; adding the queues does not change the
matching code.
