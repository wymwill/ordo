#pragma once
// The REFERENCE MODEL: the simplest possible correct implementation of the rules in
// src/matching/matching_engine.hpp. It exists only to be compared against MatchingEngine.
//
// Write it for obviousness, not speed:
//  * one std::map<Price, std::deque<book::RestingOrder>> per side
//    (bids iterated from the highest price, asks from the lowest)
//  * find an order by id with a plain linear search: O(n) is fine here
//  * no clever sharing with MatchingEngine. If both share code, a bug in it hides in both.
//
// When the two disagree, either one can be wrong: the spec in matching_engine.hpp decides.

#include <cstddef>
#include <span>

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
  [[maybe_unused]] matching::EventSink& sink_;  // TODO(me): drop [[maybe_unused]] once used
  // TODO(me): std::map + std::deque per side
};

}  // namespace lob::testing
