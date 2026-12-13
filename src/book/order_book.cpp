#include "book/order_book.hpp"

namespace lob::book {

OrderBook::OrderBook(std::size_t expected_orders)
    : pool_(expected_orders),
      index_memory_(std::make_unique<std::pmr::unsynchronized_pool_resource>()),
      index_(index_memory_.get()) {
  index_.reserve(expected_orders);
}

bool OrderBook::add(const RestingOrder& order) {
  if (order.qty == 0) return false;
  const auto [it, inserted] = index_.try_emplace(order.id, Pool::kNull);
  if (!inserted) return false;

  const Index slot = pool_.allocate(order);
  it->second = slot;
  on_side(order.side, [&](auto& levels) {
    Level& level = levels.get_or_create(order.price);
    if (level.tail == Pool::kNull) {
      level.head = slot;
    } else {
      pool_[level.tail].next = slot;
      pool_[slot].prev = level.tail;
    }
    level.tail = slot;
    ++level.count;
    level.total_qty += order.qty;
  });
  return true;
}

void OrderBook::unlink(Index slot) {
  const Pool::Slot& node = pool_[slot];
  const RestingOrder& order = node.value;
  on_side(order.side, [&](auto& levels) {
    Level& level = *levels.find(order.price);
    if (node.prev == Pool::kNull) {
      level.head = node.next;
    } else {
      pool_[node.prev].next = node.next;
    }
    if (node.next == Pool::kNull) {
      level.tail = node.prev;
    } else {
      pool_[node.next].prev = node.prev;
    }
    --level.count;
    level.total_qty -= order.qty;
    if (level.empty()) levels.erase(order.price);
  });
  pool_.release(slot);
}

bool OrderBook::remove(OrderId id) {
  const auto found = index_.find(id);
  if (found == index_.end()) return false;
  unlink(found->second);
  index_.erase(found);
  return true;
}

bool OrderBook::reduce(OrderId id, Qty by) {
  const auto found = index_.find(id);
  if (found == index_.end() || by == 0) return false;
  RestingOrder& order = pool_[found->second].value;
  if (by > order.qty) return false;
  if (by == order.qty) {
    unlink(found->second);
    index_.erase(found);
    return true;
  }

  order.qty -= by;
  on_side(order.side, [&](auto& levels) { levels.find(order.price)->total_qty -= by; });
  return true;
}

const RestingOrder* OrderBook::find(OrderId id) const {
  const auto found = index_.find(id);
  return found == index_.end() ? nullptr : &pool_[found->second].value;
}

std::optional<Price> OrderBook::best_price(Side side) const {
  return on_side(side, [](const auto& levels) -> std::optional<Price> {
    if (levels.empty()) return std::nullopt;
    return levels.best_price();
  });
}

const RestingOrder* OrderBook::front(Side side) const {
  return on_side(side, [this](const auto& levels) -> const RestingOrder* {
    if (levels.empty()) return nullptr;
    return &pool_[levels.best_level().head].value;
  });
}

std::size_t OrderBook::depth(Side side, std::span<LevelView> out) const {
  return on_side(side, [&](const auto& levels) {
    std::size_t n = 0;
    if (out.empty()) return n;
    levels.for_each([&](Price price, const Level& level) {
      out[n++] =
          LevelView{.price = price, .total_qty = level.total_qty, .order_count = level.count};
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
      if (level.empty()) ok = false;
      std::uint64_t sum = 0;
      std::uint32_t count = 0;
      Index prev = Pool::kNull;
      for (Index i = level.head; ok && i != Pool::kNull; prev = i, i = pool_[i].next) {
        const Pool::Slot& node = pool_[i];
        const RestingOrder& o = node.value;
        if (node.prev != prev || count == level.count) ok = false;
        if (o.qty == 0 || o.side != side || o.price != price) ok = false;
        sum += o.qty;
        ++count;
        ++orders_in_levels;
        const auto found = index_.find(o.id);
        if (found == index_.end() || found->second != i) ok = false;
      }
      if (level.tail != prev || count != level.count || sum != level.total_qty) ok = false;
      return ok;
    });
    return ok && level_count == levels.level_count();
  };

  if (!check_side(Side::Buy, bids_) || !check_side(Side::Sell, asks_)) return false;
  return orders_in_levels == index_.size() && pool_.size() == index_.size();
}

}  // namespace lob::book
