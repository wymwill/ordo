#pragma once
// The resting orders of ONE instrument, both sides.
//
// The book is storage plus queries. It never decides whether orders cross: the matching
// engine (or the feed replayer, for someone else's book) tells it exactly what to change.
// That split is what lets M4 reuse this class to rebuild NASDAQ's book from ITCH data.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "core/types.hpp"

namespace lob::book {

/// One order resting in the book. `qty` is the remaining open quantity, always > 0.
struct RestingOrder {
  OrderId id{};
  ClientId client{};
  Side side{};
  Price price{};
  Qty qty{};
  bool operator==(const RestingOrder&) const = default;
};

/// Aggregated view of one price level: what depth queries and market data show.
struct LevelView {
  Price price{};
  std::uint64_t total_qty{};  ///< Sum of the remaining qty of every order at this price.
  std::uint32_t order_count{};
  bool operator==(const LevelView&) const = default;
};

/// Invariants (the M1 invariant checker asserts these after every operation in Debug):
///  1. Every resting order has qty > 0 and an id unique within the book.
///  2. A level's total_qty == the sum of its orders' qty. Empty levels do not exist.
///  3. Within a level, orders are in arrival (FIFO) order.
/// "Not crossed" is NOT a book invariant: the engine guarantees it for its own book, but a
/// feed may legitimately show a crossed book for a moment.
class OrderBook {
 public:
  // ---- mutations --------------------------------------------------------------------------

  /// Appends `order` at the BACK of the queue at (order.side, order.price), creating the
  /// level if needed. Returns false and changes nothing if order.qty == 0 or order.id is
  /// already in the book.
  bool add(const RestingOrder& order);

  /// Removes the order completely (and its level if that becomes empty).
  /// Returns false and changes nothing if the id is unknown.
  bool remove(OrderId id);

  /// Reduces the order's qty by `by` while KEEPING its queue position (fills and
  /// qty-down modifies). If the qty reaches 0 the order is removed as by remove().
  /// Returns false and changes nothing if the id is unknown, by == 0 or by > remaining qty.
  bool reduce(OrderId id, Qty by);

  // ---- queries (none allocate) --------------------------------------------------------------

  /// The order with this id, or nullptr. Pointer is valid until the next mutation.
  [[nodiscard]] const RestingOrder* find(OrderId id) const;

  /// Best price on `side` (highest bid, lowest ask), or nullopt if that side is empty.
  [[nodiscard]] std::optional<Price> best_price(Side side) const;

  /// The next order to trade on `side`: the OLDEST order at the best price, or nullptr if
  /// the side is empty. Pointer is valid until the next mutation.
  [[nodiscard]] const RestingOrder* front(Side side) const;

  /// Writes up to out.size() levels of `side` into `out`, best price first.
  /// Returns how many were written (fewer if the side has fewer levels).
  std::size_t depth(Side side, std::span<LevelView> out) const;

  /// Number of resting orders on both sides.
  [[nodiscard]] std::size_t order_count() const;

  [[nodiscard]] bool empty() const { return order_count() == 0; }

  /// Walks the whole internal structure (slow, O(orders)) and returns true iff invariants 1-3
  /// hold AND every index you keep agrees with the levels (e.g. every order reachable by id is
  /// in its level's queue and vice versa). The engine asserts this after every command in
  /// Debug builds, so a bookkeeping bug fails at the exact command that caused it.
  [[nodiscard]] bool check_invariants() const;

 private:
  // TODO(me): storage. M1: anything correct and simple (e.g. one ordered map of levels per
  // side, a FIFO per level, a hash map from id to order). M3 replaces it piece by piece.
};

}  // namespace lob::book
