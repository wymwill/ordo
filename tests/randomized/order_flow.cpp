#include "order_flow.hpp"

#include <algorithm>

namespace lob::testing {

using namespace lob::matching;

Price OrderFlow::random_price(Side side) {
  const auto offset = static_cast<Price>(rng_.below(static_cast<std::uint64_t>(cfg_.half_range)));
  if (rng_.chance(cfg_.passive_pct)) {
    // Passive: buys at or below mid, sells above it. These build the book.
    return side == Side::Buy ? cfg_.mid - offset : cfg_.mid + 1 + offset;
  }
  // Anywhere in the range: often crosses and trades.
  return cfg_.mid - cfg_.half_range +
         static_cast<Price>(rng_.below(static_cast<std::uint64_t>(2 * cfg_.half_range + 1)));
}

Qty OrderFlow::random_qty() {
  const Qty max = rng_.chance(5) ? cfg_.max_big_qty : cfg_.max_qty;
  return static_cast<Qty>(1 + rng_.below(max));
}

OrderId OrderFlow::random_live_id(const Ledger& ledger) {
  return ledger.live_id_at(rng_.below(ledger.live_count()));
}

Command OrderFlow::next(const Ledger& ledger) {
  if (ledger.live_count() == 0) return new_order(ledger);
  if (ledger.live_count() > cfg_.max_live && rng_.chance(60)) return cancel(ledger);

  // Fewer cancels while the book is thin, so queues get deep and big orders sweep levels.
  const unsigned cancel_pct = ledger.live_count() < cfg_.min_live ? 8 : 25;
  const auto roll = rng_.below(100);
  if (roll < cancel_pct) return cancel(ledger);
  if (roll < cancel_pct + 18) return modify(ledger);
  return new_order(ledger);
}

Command OrderFlow::new_order(const Ledger& ledger) {
  NewOrder order;
  order.client = static_cast<ClientId>(1 + rng_.below(4));
  order.side = rng_.chance(50) ? Side::Buy : Side::Sell;
  order.price = random_price(order.side);
  order.qty = random_qty();

  const auto type_roll = rng_.below(100);
  order.type = type_roll < 75   ? OrderType::Limit
               : type_roll < 85 ? OrderType::ImmediateOrCancel
               : type_roll < 93 ? OrderType::FillOrKill
                                : OrderType::Market;

  // Ids: mostly fresh; sometimes an old id (duplicate if still live, legal reuse if gone).
  if (next_id_ > 1 && rng_.chance(2)) {
    order.id = 1 + rng_.below(next_id_ - 1);
  } else if (ledger.live_count() > 0 && rng_.chance(1)) {
    order.id = random_live_id(ledger);  // guaranteed DuplicateId
  } else {
    order.id = next_id_++;
  }

  // Invalid input, about 1% each.
  if (rng_.chance(1)) order.qty = 0;
  if (rng_.chance(1)) order.price = -static_cast<Price>(rng_.below(2));  // 0 or -1
  return order;
}

Command OrderFlow::cancel(const Ledger& ledger) {
  if (rng_.chance(5)) {
    return CancelOrder{.id = next_id_ + 1'000'000};  // never issued: UnknownId
  }
  if (rng_.chance(3)) {
    return CancelOrder{.id = 1 + rng_.below(next_id_)};  // may be gone already
  }
  return CancelOrder{.id = random_live_id(ledger)};
}

Command OrderFlow::modify(const Ledger& ledger) {
  if (rng_.chance(4)) {
    return ModifyOrder{.id = next_id_ + 1'000'000, .new_price = 100, .new_qty = 1};
  }
  const OrderId id = random_live_id(ledger);
  const LedgerOrder& order = *ledger.find(id);
  ModifyOrder m{.id = id, .new_price = order.price, .new_qty = order.qty};

  const auto roll = rng_.below(100);
  if (roll < 35) {  // qty down, same price: keeps priority
    m.new_qty = static_cast<Qty>(1 + rng_.below(order.qty));
  } else if (roll < 45) {  // unchanged: keeps priority
  } else if (roll < 65) {  // qty up, same price: loses priority
    m.new_qty = order.qty + static_cast<Qty>(1 + rng_.below(cfg_.max_qty));
  } else {  // new price, may cross and trade
    m.new_price = random_price(order.side);
    m.new_qty = random_qty();
  }
  if (rng_.chance(2)) m.new_qty = 0;
  if (rng_.chance(2)) m.new_price = 0;
  return m;
}

}  // namespace lob::testing
