#pragma once
// Straightforward implementation of the rules in matching_engine.hpp, used only as an
// independent oracle for the differential test. Favors clarity over speed.

#include <cstddef>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "book/order_book.hpp"
#include "matching/commands.hpp"
#include "matching/events.hpp"

namespace lob::testing {

class ReferenceEngine {
 public:
  explicit ReferenceEngine(matching::EventSink& sink) : sink_(sink) {}

  /// Same contract as MatchingEngine::apply: identical events, in identical order.
  void apply(const matching::Command& command);

  /// Same contract as OrderBook::depth / order_count.
  std::size_t depth(Side side, std::span<book::LevelView> out) const;
  [[nodiscard]] std::size_t order_count() const;

 private:
  using Queue = std::deque<book::RestingOrder>;

  struct Found {
    Side side;
    Price price;
    std::size_t pos;
  };

  void on_new(const matching::NewOrder& order);
  void on_cancel(const matching::CancelOrder& cancel);
  void on_modify(const matching::ModifyOrder& modify);

  /// Trades an aggressor against `other_levels`, appending events to `out`.
  /// Returns the quantity left over.
  static Qty sweep(std::map<Price, Queue>& other_levels, OrderId id, Side side,
                   matching::OrderType type, Price limit, Qty qty,
                   std::vector<matching::Event>& out);
  void rest_or_cancel(OrderId id, ClientId client, Side side, matching::OrderType type, Price price,
                      Qty remaining);

  std::map<Price, Queue>& levels(Side side) { return side == Side::Buy ? bids_ : asks_; }
  const std::map<Price, Queue>& levels(Side side) const {
    return side == Side::Buy ? bids_ : asks_;
  }
  [[nodiscard]] std::optional<Found> find(OrderId id) const;
  [[nodiscard]] std::uint64_t total_at(Side side, Price price) const;
  void emit(const matching::Event& event) { sink_.on_event(event); }

  matching::EventSink& sink_;
  std::map<Price, Queue> bids_;
  std::map<Price, Queue> asks_;
};

}  // namespace lob::testing
