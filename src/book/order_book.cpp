#include "book/order_book.hpp"

#include <iterator>

namespace lob::book {

bool OrderBook::add(const RestingOrder& order) {
  if (order.qty == 0 || index_.contains(order.id)) return false;

  const auto it = on_side(order.side, [&](auto& levels) {
    Level& level = levels[order.price];
    level.orders.push_back(order);
    level.total_qty += order.qty;
    return std::prev(level.orders.end());
  });
  index_.emplace(order.id, Locator{order.side, order.price, it});
  return true;
}

bool OrderBook::remove(OrderId id) {
  const auto found = index_.find(id);
  if (found == index_.end()) return false;
  const Locator loc = found->second;

  on_side(loc.side, [&](auto& levels) {
    const auto level_it = levels.find(loc.price);
    Level& level = level_it->second;
    level.total_qty -= loc.it->qty;
    level.orders.erase(loc.it);
    if (level.orders.empty()) levels.erase(level_it);
  });
  index_.erase(found);
  return true;
}

bool OrderBook::reduce(OrderId id, Qty by) {
  const auto found = index_.find(id);
  if (found == index_.end() || by == 0) return false;
  const Locator loc = found->second;
  if (by > loc.it->qty) return false;
  if (by == loc.it->qty) return remove(id);

  loc.it->qty -= by;
  on_side(loc.side, [&](auto& levels) { levels.find(loc.price)->second.total_qty -= by; });
  return true;
}

const RestingOrder* OrderBook::find(OrderId id) const {
  const auto found = index_.find(id);
  return found == index_.end() ? nullptr : &*found->second.it;
}

std::optional<Price> OrderBook::best_price(Side side) const {
  return on_side(side, [](const auto& levels) -> std::optional<Price> {
    if (levels.empty()) return std::nullopt;
    return levels.begin()->first;
  });
}

const RestingOrder* OrderBook::front(Side side) const {
  return on_side(side, [](const auto& levels) -> const RestingOrder* {
    if (levels.empty()) return nullptr;
    return &levels.begin()->second.orders.front();
  });
}

std::size_t OrderBook::depth(Side side, std::span<LevelView> out) const {
  return on_side(side, [&](const auto& levels) {
    std::size_t n = 0;
    for (const auto& [price, level] : levels) {
      if (n == out.size()) break;
      out[n++] = LevelView{.price = price,
                           .total_qty = level.total_qty,
                           .order_count = static_cast<std::uint32_t>(level.orders.size())};
    }
    return n;
  });
}

std::uint64_t OrderBook::level_qty(Side side, Price price) const {
  return on_side(side, [&](const auto& levels) -> std::uint64_t {
    const auto found = levels.find(price);
    return found == levels.end() ? 0 : found->second.total_qty;
  });
}

std::size_t OrderBook::order_count() const { return index_.size(); }

bool OrderBook::check_invariants() const {
  std::size_t orders_in_levels = 0;

  const auto check_side = [&](Side side, const auto& levels) {
    for (const auto& [price, level] : levels) {
      if (level.orders.empty()) return false;
      std::uint64_t sum = 0;
      for (const RestingOrder& o : level.orders) {
        if (o.qty == 0 || o.side != side || o.price != price) return false;
        sum += o.qty;
        ++orders_in_levels;
        const auto found = index_.find(o.id);
        if (found == index_.end()) return false;
        const Locator& loc = found->second;
        if (loc.side != side || loc.price != price || &*loc.it != &o) return false;
      }
      if (sum != level.total_qty) return false;
    }
    return true;
  };

  if (!check_side(Side::Buy, bids_) || !check_side(Side::Sell, asks_)) return false;
  return orders_in_levels == index_.size();
}

}  // namespace lob::book
