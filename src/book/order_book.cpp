#include "book/order_book.hpp"

#include <iterator>

namespace lob::book {

bool OrderBook::add(const RestingOrder& order) {
  if (order.qty == 0 || index_.contains(order.id)) return false;

  const auto it = on_side(order.side, [&](auto& levels) {
    Level& level = levels.get_or_create(order.price);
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
    Level& level = *levels.find(loc.price);
    level.total_qty -= loc.it->qty;
    level.orders.erase(loc.it);
    if (level.orders.empty()) levels.erase(loc.price);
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
  on_side(loc.side, [&](auto& levels) { levels.find(loc.price)->total_qty -= by; });
  return true;
}

const RestingOrder* OrderBook::find(OrderId id) const {
  const auto found = index_.find(id);
  return found == index_.end() ? nullptr : &*found->second.it;
}

std::optional<Price> OrderBook::best_price(Side side) const {
  return on_side(side, [](const auto& levels) -> std::optional<Price> {
    if (levels.empty()) return std::nullopt;
    return levels.best_price();
  });
}

const RestingOrder* OrderBook::front(Side side) const {
  return on_side(side, [](const auto& levels) -> const RestingOrder* {
    if (levels.empty()) return nullptr;
    return &levels.best_level().orders.front();
  });
}

std::size_t OrderBook::depth(Side side, std::span<LevelView> out) const {
  return on_side(side, [&](const auto& levels) {
    std::size_t n = 0;
    if (out.empty()) return n;
    levels.for_each([&](Price price, const Level& level) {
      out[n++] = LevelView{.price = price,
                           .total_qty = level.total_qty,
                           .order_count = static_cast<std::uint32_t>(level.orders.size())};
      return n < out.size();
    });
    return n;
  });
}

std::uint64_t OrderBook::level_qty(Side side, Price price) const {
  return on_side(side, [&](const auto& levels) -> std::uint64_t {
    const Level* level = levels.find(price);
    return level == nullptr ? 0 : level->total_qty;
  });
}

std::size_t OrderBook::order_count() const { return index_.size(); }

bool OrderBook::check_invariants() const {
  std::size_t orders_in_levels = 0;

  const auto check_side = [&](Side side, const auto& levels) {
    if (!levels.check()) return false;
    bool ok = true;
    std::size_t level_count = 0;
    std::optional<Price> previous;
    levels.for_each([&](Price price, const Level& level) {
      ++level_count;
      // Best first: strictly descending bids, strictly ascending asks.
      if (previous && (side == Side::Buy ? price >= *previous : price <= *previous)) ok = false;
      previous = price;
      if (level.orders.empty()) ok = false;
      std::uint64_t sum = 0;
      for (const RestingOrder& o : level.orders) {
        if (o.qty == 0 || o.side != side || o.price != price) ok = false;
        sum += o.qty;
        ++orders_in_levels;
        const auto found = index_.find(o.id);
        if (found == index_.end()) {
          ok = false;
          continue;
        }
        const Locator& loc = found->second;
        if (loc.side != side || loc.price != price || &*loc.it != &o) ok = false;
      }
      if (sum != level.total_qty) ok = false;
      return ok;
    });
    return ok && level_count == levels.level_count();
  };

  if (!check_side(Side::Buy, bids_) || !check_side(Side::Sell, asks_)) return false;
  return orders_in_levels == index_.size();
}

}  // namespace lob::book
