#pragma once
// Price-time priority matching for one instrument. Deterministic: output depends only on the
// sequence of commands.

#include "book/order_book.hpp"
#include "matching/commands.hpp"
#include "matching/events.hpp"

namespace lob::matching {

/// What the engine needs from a sink: on_event() callable with every event type. The engine
/// passes the concrete event (Trade, LevelUpdate, ...), so a sink may overload or template on it
/// and never build an Event variant; EventSink takes them through the implicit conversion.
template <class S>
concept EventSinkFor = requires(S& sink) {
  sink.on_event(OrderAccepted{});
  sink.on_event(OrderRejected{});
  sink.on_event(Trade{});
  sink.on_event(OrderCancelled{});
  sink.on_event(OrderModified{});
  sink.on_event(LevelUpdate{});
};

/// The engine, generic over where its events go. With a concrete sink type every event is a
/// direct (inlinable) call; MatchingEngine below is the virtual-sink instance used by tests,
/// replay and the differential runner.
template <EventSinkFor Sink>
class BasicMatchingEngine {
 public:
  explicit BasicMatchingEngine(Sink& sink) : sink_(sink) {}

  /// Dispatches to on_new / on_cancel / on_modify. In Debug builds it then asserts that the
  /// book's invariants hold and that the book is not crossed.
  void apply(const Command& command);

  /// NEW ORDER
  ///
  /// Validation, in this order. The first failure emits OrderRejected and nothing else:
  ///   1. qty == 0                                -> InvalidQty
  ///   2. type != Market and price <= 0           -> InvalidPrice
  ///   3. id is already resting in the book       -> DuplicateId
  /// Otherwise emit OrderAccepted.
  ///
  /// A resting price is ACCEPTABLE when: Buy limit -> ask <= price; Sell limit -> bid >= price;
  /// Market -> any price.
  ///
  /// FillOrKill only: first sum the qty available at acceptable prices. If it is < qty, emit
  /// OrderCancelled{qty, FokNotFillable} and stop. No trades, book unchanged.
  ///
  /// Matching: while qty remains and the opposite side's best price is acceptable:
  ///   * take the opposite side's front() order (best price, oldest first)
  ///   * fill = min(remaining, resting qty), at the RESTING order's price
  ///   * emit Trade, then LevelUpdate for that resting level (new total, 0 if emptied)
  ///   * a fully filled resting order leaves the book
  ///
  /// Remainder (qty > 0 after matching):
  ///   * Limit             -> rests at its price, back of the queue; emit LevelUpdate
  ///   * ImmediateOrCancel -> emit OrderCancelled{remaining, IocRemainder}
  ///   * Market            -> emit OrderCancelled{remaining, MarketNoLiquidity}
  ///   * FillOrKill        -> cannot happen (checked up front)
  ///
  /// After every command the book is NOT crossed: best bid < best ask whenever both exist.
  /// Self-trades are allowed for now (no self-trade prevention yet).
  void on_new(const NewOrder& order);

  /// CANCEL
  ///   * id not resting -> OrderRejected{UnknownId}
  ///   * else remove it; emit OrderCancelled{remaining, UserRequested}, then LevelUpdate.
  void on_cancel(const CancelOrder& cancel);

  /// MODIFY (new_qty is the new REMAINING qty)
  ///
  /// Validation, in order: id not resting -> UnknownId; new_qty == 0 -> InvalidQty;
  /// new_price <= 0 -> InvalidPrice. Rejections change nothing.
  ///
  ///   * same price and new_qty <= current qty: reduce in place, KEEPING queue priority.
  ///     Emit OrderModified{kept_priority = true}, then LevelUpdate if the qty changed.
  ///   * price changed or qty increased: LOSES priority. Emit OrderModified{kept_priority =
  ///     false}, then remove the order (LevelUpdate) and re-enter it as a Limit order with the
  ///     same id, client and side, following the on_new matching and remainder rules (so a
  ///     re-priced order may trade immediately). No second OrderAccepted.
  void on_modify(const ModifyOrder& modify);

  [[nodiscard]] const book::OrderBook& book() const noexcept { return book_; }

  /// true iff both sides are non-empty and best bid >= best ask. Never true after apply().
  [[nodiscard]] bool is_crossed() const;

 private:
  /// The matching loop shared by on_new and the priority-losing branch of on_modify: trade
  /// against the opposite side while prices are acceptable, then rest, cancel or drop the
  /// remainder according to `type`. Emits Trade / LevelUpdate / OrderCancelled as specified.
  void match_and_rest(OrderId id, ClientId client, Side side, OrderType type, Price price, Qty qty);

  book::OrderBook book_;
  Sink& sink_;
};

using MatchingEngine = BasicMatchingEngine<EventSink>;

}  // namespace lob::matching

#include "matching/matching_engine_impl.hpp"

namespace lob::matching {

// Compiled once in matching_engine.cpp.
extern template class BasicMatchingEngine<EventSink>;

}  // namespace lob::matching
