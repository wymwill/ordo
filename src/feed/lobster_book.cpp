#include "feed/lobster_book.hpp"

#include <algorithm>
#include <limits>
#include <type_traits>
#include <variant>
#include <vector>

namespace lob::feed {

OrderId LobsterBook::placeholder_id(Side side, Price price) noexcept {
  const auto side_bit = side == Side::Sell ? (std::uint64_t{1} << 62) : 0;
  return (std::uint64_t{1} << 63) | side_bit |
         (static_cast<std::uint64_t>(price) & ((std::uint64_t{1} << 62) - 1));
}

bool LobsterBook::start(std::span<const SnapshotLevel> asks, std::span<const SnapshotLevel> bids,
                        const FeedEvent* first) {
  const auto seed = [&](Side side, std::span<const SnapshotLevel> levels) {
    for (const SnapshotLevel& level : levels) {
      if (level.size == 0) continue;
      if (level.size > std::numeric_limits<Qty>::max()) return false;
      const book::RestingOrder order{.id = placeholder_id(side, level.price),
                                     .client = 0,
                                     .side = side,
                                     .price = level.price,
                                     .qty = static_cast<Qty>(level.size)};
      if (!book_.add(order)) return false;
    }
    return true;
  };
  if (!seed(Side::Sell, asks) || !seed(Side::Buy, bids)) return false;
  if (first == nullptr) return true;

  // The row already shows the effect of message 1. Only an add needs work: its qty is inside
  // a placeholder and must become a real order so later messages can find it by id.
  // A reduce or delete of a pre-file order is already reflected in the placeholder.
  if (const auto* add = std::get_if<FeedAdd>(first)) {
    const OrderId pid = placeholder_id(add->side, add->price);
    const book::RestingOrder* placeholder = book_.find(pid);
    if (placeholder != nullptr) {
      if (placeholder->qty < add->qty) return false;
      book_.reduce(pid, add->qty);  // the new order goes behind the pre-file orders
    }
    return book_.add(book::RestingOrder{
        .id = add->id, .client = 0, .side = add->side, .price = add->price, .qty = add->qty});
  }
  return true;
}

std::uint64_t LobsterBook::take_from_level(Side side, Price price, std::uint64_t qty,
                                           OrderId skip) {
  // Placeholder first (orders we never saw), then other orders at the level, newest first.
  // Which order left only matters for later messages about it, and those come back here.
  const OrderId pid = placeholder_id(side, price);
  if (const book::RestingOrder* placeholder = book_.find(pid)) {
    const Qty take = static_cast<Qty>(std::min<std::uint64_t>(qty, placeholder->qty));
    book_.reduce(pid, take);
    qty -= take;
  }
  if (qty == 0) return 0;
  std::vector<book::RestingOrder> orders;
  book_.for_each_order(side, price, [&](const book::RestingOrder& o) {
    if (o.id != skip) orders.push_back(o);
  });
  for (auto it = orders.rbegin(); it != orders.rend() && qty > 0; ++it) {
    const Qty take = static_cast<Qty>(std::min<std::uint64_t>(qty, it->qty));
    book_.reduce(it->id, take);
    qty -= take;
  }
  return qty;
}

bool LobsterBook::remove_qty(OrderId id, Side side, Price price, Qty qty) {
  std::uint64_t left = qty;
  if (const book::RestingOrder* order = book_.find(id)) {
    side = order->side;
    price = order->price;
    const Qty take = std::min(qty, order->qty);
    book_.reduce(id, take);
    left -= take;
    if (left == 0) return true;
  }
  ++placeholder_hits_;
  if (take_from_level(side, price, left, id) != 0) {
    --placeholder_hits_;
    ++untracked_;
  }
  return true;
}

bool LobsterBook::apply(const FeedEvent& event) {
  return std::visit(
      [this](const auto& e) -> bool {
        using T = std::decay_t<decltype(e)>;
        if constexpr (std::is_same_v<T, FeedReduce>) {
          if (e.qty == 0) return false;
          return remove_qty(e.id, e.side, e.price, e.qty);
        } else if constexpr (std::is_same_v<T, FeedDelete>) {
          return remove_qty(e.id, e.side, e.price, e.qty);
        } else {
          return feed::apply(e, book_);
        }
      },
      event);
}

namespace {

/// True iff `price` is strictly worse than `bound` on `side` (lower bid, higher ask).
bool worse(Side side, Price price, Price bound) {
  return side == Side::Buy ? price < bound : price > bound;
}

bool full(std::span<const SnapshotLevel> levels) {
  return !levels.empty() && levels.back().size != 0;
}

}  // namespace

void LobsterBook::set_level(Side side, Price price, std::uint64_t qty) {
  std::vector<book::RestingOrder> orders;
  book_.for_each_order(side, price, [&](const book::RestingOrder& o) { orders.push_back(o); });
  std::uint64_t have = 0;
  for (const auto& o : orders) have += o.qty;
  if (have == qty) return;

  const OrderId pid = placeholder_id(side, price);
  if (qty > have) {
    // Unknown depth surfaced: grow the placeholder by the difference.
    const book::RestingOrder* placeholder = book_.find(pid);
    const std::uint64_t target = qty - have + (placeholder ? placeholder->qty : 0);
    book_.remove(pid);
    book_.add(book::RestingOrder{
        .id = pid,
        .client = 0,
        .side = side,
        .price = price,
        .qty = static_cast<Qty>(std::min<std::uint64_t>(target, std::numeric_limits<Qty>::max()))});
    return;
  }
  // Orders left the level while it was out of view.
  take_from_level(side, price, have - qty, 0);
}

std::size_t LobsterBook::sync_side(Side side, std::span<const SnapshotLevel> prev,
                                   std::span<const SnapshotLevel> cur) {
  if (!full(prev)) return 0;  // the whole side was visible: nothing hidden can surface
  const Price bound = prev.back().price;
  const bool cur_full = full(cur);
  const Price limit = cur_full ? cur.back().price : 0;
  const auto in_region = [&](Price p) {
    return worse(side, p, bound) && (!cur_full || !worse(side, p, limit));
  };

  std::size_t changed = 0;
  // Our levels in the region that the snapshot does not show are stale.
  std::vector<Price> ours;
  book_.for_each_level(side, [&](const book::LevelView& level) {
    if (cur_full && worse(side, level.price, limit)) return false;
    if (in_region(level.price)) ours.push_back(level.price);
    return true;
  });
  for (const Price p : ours) {
    const bool shown = std::any_of(cur.begin(), cur.end(), [&](const SnapshotLevel& l) {
      return l.size != 0 && l.price == p;
    });
    if (!shown) {
      set_level(side, p, 0);
      ++changed;
    }
  }
  for (const SnapshotLevel& level : cur) {
    if (level.size == 0 || !in_region(level.price)) continue;
    if (book_.level_qty(side, level.price) != level.size) {
      set_level(side, level.price, level.size);
      ++changed;
    }
  }
  return changed;
}

std::size_t LobsterBook::sync_revealed(std::span<const SnapshotLevel> prev_asks,
                                       std::span<const SnapshotLevel> prev_bids,
                                       std::span<const SnapshotLevel> cur_asks,
                                       std::span<const SnapshotLevel> cur_bids) {
  const std::size_t changed =
      sync_side(Side::Sell, prev_asks, cur_asks) + sync_side(Side::Buy, prev_bids, cur_bids);
  revealed_levels_ += changed;
  return changed;
}

}  // namespace lob::feed
