#pragma once
// Resting orders of one instrument. Storage and queries only: callers decide what changes.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <memory_resource>
#include <optional>
#include <span>
#include <unordered_map>

#include "book/order_pool.hpp"
#include "book/price_ladder.hpp"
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

/// Invariants:
///  1. Every resting order has qty > 0 and an id unique within the book.
///  2. A level's total_qty == the sum of its orders' qty. Empty levels do not exist.
///  3. Within a level, orders are in arrival (FIFO) order.
/// "Not crossed" is NOT a book invariant: the engine guarantees it for its own book, but a
/// feed may legitimately show a crossed book for a moment.
///
/// Memory: orders live in a slot pool and each level chains its orders through the slots, and
/// the id index draws its nodes from a recycling pool. Once the book has seen its peak number of
/// resting orders and price range, add/remove/reduce do not allocate.
class OrderBook {
 public:
  static constexpr std::size_t kDefaultCapacity = 4096;

  /// Preallocates room for `expected_orders` resting orders; the book grows past it if needed.
  explicit OrderBook(std::size_t expected_orders = kDefaultCapacity);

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

  /// Total remaining qty resting at (side, price), or 0 if there is no such level.
  [[nodiscard]] std::uint64_t level_qty(Side side, Price price) const;

  /// Calls fn(const LevelView&) for each level of `side`, best price first, until fn returns
  /// false. Lets callers walk as deep as they need without a buffer.
  template <class Fn>
  void for_each_level(Side side, Fn&& fn) const {
    on_side(side, [&](const auto& levels) {
      levels.for_each([&](Price price, const Level& level) {
        return static_cast<bool>(fn(
            LevelView{.price = price, .total_qty = level.total_qty, .order_count = level.count}));
      });
    });
  }

  /// Calls fn(const RestingOrder&) for each order at (side, price), oldest first.
  template <class Fn>
  void for_each_order(Side side, Price price, Fn&& fn) const {
    on_side(side, [&](const auto& levels) {
      const Level* level = levels.find(price);
      if (level == nullptr) return;
      for (Index i = level->head; i != Pool::kNull; i = pool_[i].next) fn(pool_[i].value);
    });
  }

  /// Number of resting orders on both sides.
  [[nodiscard]] std::size_t order_count() const;

  [[nodiscard]] bool empty() const { return order_count() == 0; }

  /// Walks the whole internal structure (slow, O(orders)) and returns true iff invariants 1-3
  /// hold AND every index agrees with the levels (e.g. every order reachable by id is
  /// in its level's queue and vice versa). The engine asserts this after every command in
  /// Debug builds, so a bookkeeping bug fails at the exact command that caused it.
  [[nodiscard]] bool check_invariants() const;

 private:
  using Pool = SlotPool<RestingOrder>;
  using Index = Pool::Index;

  /// All orders resting at one price: an intrusive FIFO through the pool slots' prev/next links.
  /// head trades next; new orders join at tail.
  struct Level {
    Index head = Pool::kNull;
    Index tail = Pool::kNull;
    std::uint32_t count = 0;
    std::uint64_t total_qty = 0;  ///< Sum of the queued orders' qty (invariant 2).
    [[nodiscard]] bool empty() const { return count == 0; }
  };

  using BidLevels = PriceLadder<Level, Side::Buy>;
  using AskLevels = PriceLadder<Level, Side::Sell>;

  /// Calls fn(bids_) or fn(asks_). The two ladders have different types (different best
  /// direction), so this lets one generic lambda serve both sides.
  template <class Fn>
  decltype(auto) on_side(Side side, Fn&& fn) {
    return side == Side::Buy ? fn(bids_) : fn(asks_);
  }
  template <class Fn>
  decltype(auto) on_side(Side side, Fn&& fn) const {
    return side == Side::Buy ? fn(bids_) : fn(asks_);
  }

  /// Unlinks the order in `slot` from its level (erasing the level if it empties) and frees it.
  void unlink(Index slot);

  Pool pool_;
  BidLevels bids_;
  AskLevels asks_;
  /// Recycles freed index nodes. Held by pointer so the book stays movable.
  std::unique_ptr<std::pmr::unsynchronized_pool_resource> index_memory_;
  std::pmr::unordered_map<OrderId, Index> index_;  ///< Order id -> pool slot.
};

}  // namespace lob::book
