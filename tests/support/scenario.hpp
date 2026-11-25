#pragma once
// Helpers for hand-written engine scenarios: short command builders and an event-list check
// that prints both lists when they differ.

#include <doctest/doctest.h>

#include <vector>

#include "matching/matching_engine.hpp"
#include "printing.hpp"

namespace lob::testing {

inline matching::NewOrder limit(OrderId id, Side side, Qty qty, Price price, ClientId client = 1) {
  return {.id = id,
          .client = client,
          .side = side,
          .type = matching::OrderType::Limit,
          .price = price,
          .qty = qty};
}
inline matching::NewOrder ioc(OrderId id, Side side, Qty qty, Price price) {
  auto o = limit(id, side, qty, price);
  o.type = matching::OrderType::ImmediateOrCancel;
  return o;
}
inline matching::NewOrder fok(OrderId id, Side side, Qty qty, Price price) {
  auto o = limit(id, side, qty, price);
  o.type = matching::OrderType::FillOrKill;
  return o;
}
inline matching::NewOrder market(OrderId id, Side side, Qty qty) {
  auto o = limit(id, side, qty, 0);
  o.type = matching::OrderType::Market;
  return o;
}
inline matching::CancelOrder cancel(OrderId id) { return {.id = id}; }
inline matching::ModifyOrder modify(OrderId id, Qty new_qty, Price new_price) {
  return {.id = id, .new_price = new_price, .new_qty = new_qty};
}

// Event builders, argument order matching the printed form ("qty@price").
inline matching::Event accepted(OrderId id) { return matching::OrderAccepted{.id = id}; }
inline matching::Event rejected(OrderId id, matching::RejectReason reason) {
  return matching::OrderRejected{.id = id, .reason = reason};
}
inline matching::Event trade(OrderId aggressor, OrderId resting, Side aggressor_side, Qty qty,
                             Price price) {
  return matching::Trade{.aggressor_id = aggressor,
                         .resting_id = resting,
                         .aggressor_side = aggressor_side,
                         .price = price,
                         .qty = qty};
}
inline matching::Event cancelled(OrderId id, Qty qty, matching::CancelReason reason) {
  return matching::OrderCancelled{.id = id, .cancelled_qty = qty, .reason = reason};
}
inline matching::Event modified(OrderId id, Qty qty, Price price, bool kept_priority) {
  return matching::OrderModified{
      .id = id, .new_price = price, .new_qty = qty, .kept_priority = kept_priority};
}
inline matching::Event level(Side side, Price price, std::uint64_t total) {
  return matching::LevelUpdate{.side = side, .price = price, .total_qty = total};
}

/// An engine plus a sink; run() applies one command and returns only that command's events.
struct Exchange {
  matching::RecordingSink sink;
  matching::MatchingEngine engine{sink};

  std::vector<matching::Event> run(const matching::Command& command) {
    sink.events.clear();
    engine.apply(command);
    return sink.events;
  }
  /// For setting up a book: applies commands and ignores their events.
  void setup(std::initializer_list<matching::Command> commands) {
    for (const auto& c : commands) run(c);
  }
  [[nodiscard]] const book::OrderBook& book() const { return engine.book(); }
};

}  // namespace lob::testing

/// CHECK that two event lists are equal; on failure print both, one event per line.
#define CHECK_EVENTS(actual, ...)                                                              \
  do {                                                                                         \
    const std::vector<::lob::matching::Event> lob_expected_{__VA_ARGS__};                      \
    const auto lob_actual_ = (actual);                                                         \
    CHECK_MESSAGE(lob_actual_ == lob_expected_, "\nexpected:\n"                                \
                                                    << ::lob::testing::describe(lob_expected_) \
                                                    << "actual:\n"                             \
                                                    << ::lob::testing::describe(lob_actual_)); \
  } while (false)
