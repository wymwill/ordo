#pragma once
// Straightforward implementation of the rules in matching_engine.hpp, used only as an
// independent oracle for the differential test. Favors clarity over speed.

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
  [[maybe_unused]] matching::EventSink& sink_;
  // TODO: implement
};

}  // namespace lob::testing
