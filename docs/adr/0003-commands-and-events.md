# ADR 0003: The engine maps a stream of Commands to a stream of Events

**Status:** accepted (M0)

## Context
Testing (M1), benchmarking (M2), recovery (M5), risk (M6) and networking (M7) all need to
hook into the engine. Each one bolting on its own API would make the engine hard to test and
impossible to replay.

## Decision
* Inputs are `matching::Command = std::variant<NewOrder, CancelOrder, ModifyOrder>`, plain
  trivially copyable structs.
* Outputs are `matching::Event`, a variant of plain structs, delivered to an `EventSink`
  through one virtual call per event.
* The engine reads no clock and no randomness, so its output depends only on its input order.
* `OrderBook` is storage only; the engine and the feed replayer drive it through
  `add` / `remove` / `reduce`.
* The exact matching rules, including the order in which events are emitted, are written in
  `matching_engine.hpp`. The M1 reference model follows the same rules, so the two produce
  event streams that can be compared one to one.

## Consequences
* Journaling is "write Commands"; replay is "apply them again"; testing is "compare Events".
* `std::variant` dispatch and a virtual sink cost a few ns per op. M3 can measure them against
  templates. The interfaces stay the same either way.
* Engine output carries no timestamps; whoever needs one (gateway, publisher) adds it outside.
