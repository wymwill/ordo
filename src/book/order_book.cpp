#include "book/order_book.hpp"

// Every body below is a placeholder that compiles. Replace each with the real thing.

namespace lob::book {

bool OrderBook::add(const RestingOrder& /*order*/) {
  return false;  // TODO(me)
}

bool OrderBook::remove(OrderId /*id*/) {
  return false;  // TODO(me)
}

bool OrderBook::reduce(OrderId /*id*/, Qty /*by*/) {
  return false;  // TODO(me)
}

const RestingOrder* OrderBook::find(OrderId /*id*/) const {
  return nullptr;  // TODO(me)
}

std::optional<Price> OrderBook::best_price(Side /*side*/) const {
  return std::nullopt;  // TODO(me)
}

const RestingOrder* OrderBook::front(Side /*side*/) const {
  return nullptr;  // TODO(me)
}

std::size_t OrderBook::depth(Side /*side*/, std::span<LevelView> /*out*/) const {
  return 0;  // TODO(me)
}

std::size_t OrderBook::order_count() const {
  return 0;  // TODO(me)
}

bool OrderBook::check_invariants() const {
  return true;  // TODO(me): check invariants 1-3 and your index structures
}

}  // namespace lob::book
