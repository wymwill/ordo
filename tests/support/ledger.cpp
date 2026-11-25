#include "ledger.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <sstream>
#include <type_traits>
#include <variant>

#include "printing.hpp"

namespace lob::testing {

using namespace lob::matching;

namespace {

// Builds an error message with operator<<: fail() << "x=" << x;
class Fail {
 public:
  template <typename T>
  Fail& operator<<(const T& value) {
    os_ << value;
    return *this;
  }
  operator std::string() const { return os_.str(); }  // NOLINT: implicit on purpose

 private:
  std::ostringstream os_;
};

template <typename T>
const T* as(const Event& event) {
  return std::get_if<T>(&event);
}

}  // namespace

// ---- live order bookkeeping --------------------------------------------------------------------

const LedgerOrder* Ledger::find(OrderId id) const {
  const auto it = live_.find(id);
  return it == live_.end() ? nullptr : &it->second;
}

void Ledger::insert(const LedgerOrder& order) {
  live_.emplace(order.id, order);
  position_.emplace(order.id, ids_.size());
  ids_.push_back(order.id);
}

void Ledger::erase(OrderId id) {
  live_.erase(id);
  const std::size_t index = position_.at(id);
  position_.erase(id);
  const OrderId last = ids_.back();
  ids_.pop_back();
  if (last != id) {  // swap-remove: move the last id into the hole
    ids_[index] = last;
    position_[last] = index;
  }
}

Ledger::LevelTotals Ledger::level_totals() const {
  LevelTotals totals;
  for (const auto& [id, order] : live_) {
    auto& level = totals[{order.side, order.price}];
    level.qty += order.qty;
    ++level.count;
  }
  return totals;
}

bool Ledger::acceptable(const Aggressor& a, Price resting_price) const {
  if (a.type == OrderType::Market) return true;
  return a.side == Side::Buy ? resting_price <= a.price : resting_price >= a.price;
}

std::uint64_t Ledger::acceptable_qty(const Aggressor& a) const {
  std::uint64_t total = 0;
  for (const auto& [id, order] : live_) {
    if (order.side == opposite(a.side) && acceptable(a, order.price)) total += order.qty;
  }
  return total;
}

// ---- entry point
// ----------------------------------------------------------------------------------

std::string Ledger::check(const Command& command, std::span<const Event> events,
                          const book::OrderBook& book) {
  ++stats_.commands;
  const LevelTotals before = level_totals();
  if (std::string error = process(command, events); !error.empty()) return error;
  const LevelTotals after = level_totals();
  if (std::string error = check_level_updates(events, before, after); !error.empty()) {
    return error;
  }
  return check_book(book, after);
}

std::string Ledger::process(const Command& command, std::span<const Event> events) {
  return std::visit(
      [&](const auto& cmd) -> std::string {
        using T = std::decay_t<decltype(cmd)>;
        if constexpr (std::is_same_v<T, NewOrder>) {
          return process_new(cmd, events);
        } else if constexpr (std::is_same_v<T, CancelOrder>) {
          return process_cancel(cmd, events);
        } else {
          return process_modify(cmd, events);
        }
      },
      command);
}

namespace {

// The whole event list must be exactly one OrderRejected{id, reason}.
std::string expect_reject(OrderId id, RejectReason reason, std::span<const Event> events) {
  const Event expected = OrderRejected{.id = id, .reason = reason};
  if (events.size() != 1 || events[0] != expected) {
    return Fail() << "expected exactly " << expected << ", got:\n" << describe(events);
  }
  return {};
}

}  // namespace

// ---- new order
// ---------------------------------------------------------------------------------------

std::string Ledger::process_new(const NewOrder& order, std::span<const Event> events) {
  std::optional<RejectReason> reason;
  if (order.qty == 0) {
    reason = RejectReason::InvalidQty;
  } else if (order.type != OrderType::Market && order.price <= 0) {
    reason = RejectReason::InvalidPrice;
  } else if (live_.contains(order.id)) {
    reason = RejectReason::DuplicateId;
  }
  if (reason) {
    ++stats_.rejected;
    return expect_reject(order.id, *reason, events);
  }

  const Event accepted = OrderAccepted{.id = order.id};
  if (events.empty() || events[0] != accepted) {
    return Fail() << "a valid order must start with " << accepted << ", got:\n" << describe(events);
  }
  ++stats_.accepted;
  return process_aggressor(Aggressor{.id = order.id,
                                     .client = order.client,
                                     .side = order.side,
                                     .type = order.type,
                                     .price = order.price,
                                     .original = order.qty,
                                     .remaining = order.qty},
                           events.subspan(1));
}

// Matching part shared by new orders and re-entered (priority-losing) modifies.
std::string Ledger::process_aggressor(Aggressor a, std::span<const Event> events) {
  const std::uint64_t available_before = acceptable_qty(a);
  bool traded = false;
  bool finished = false;  // a cancel ends the aggressor; only LevelUpdates may follow

  for (const Event& event : events) {
    if (as<LevelUpdate>(event)) continue;  // checked in check_level_updates
    if (finished) return Fail() << "event after the order was finished: " << event;

    if (const auto* t = as<Trade>(event)) {
      if (t->aggressor_id != a.id || t->aggressor_side != a.side) {
        return Fail() << *t << " does not belong to aggressor " << a.id << ' ' << a.side;
      }
      const LedgerOrder* resting = find(t->resting_id);
      if (resting == nullptr) return Fail() << *t << ": resting order is not in the book";
      if (resting->side != opposite(a.side)) return Fail() << *t << ": resting order on same side";
      if (t->price != resting->price) {
        return Fail() << *t << ": must trade at the resting price " << resting->price;
      }
      if (!acceptable(a, t->price)) return Fail() << *t << ": price not acceptable to aggressor";
      if (t->qty == 0 || t->qty > a.remaining || t->qty > resting->qty) {
        return Fail() << *t << ": bad qty (aggressor open " << a.remaining << ", resting open "
                      << resting->qty << ')';
      }
      a.remaining -= t->qty;
      live_.at(t->resting_id).qty -= t->qty;
      if (live_.at(t->resting_id).qty == 0) erase(t->resting_id);
      traded = true;
      ++stats_.trades;
      stats_.traded_qty += t->qty;
    } else if (const auto* c = as<OrderCancelled>(event)) {
      std::optional<CancelReason> expected;
      switch (a.type) {
        case OrderType::Limit:
          break;
        case OrderType::ImmediateOrCancel:
          expected = CancelReason::IocRemainder;
          break;
        case OrderType::Market:
          expected = CancelReason::MarketNoLiquidity;
          break;
        case OrderType::FillOrKill:
          expected = CancelReason::FokNotFillable;
          break;
      }
      if (!expected || c->id != a.id || c->reason != *expected || c->cancelled_qty != a.remaining) {
        return Fail() << "unexpected " << *c << " for " << a.type << " order " << a.id
                      << " with open qty " << a.remaining;
      }
      if (a.type == OrderType::FillOrKill) {
        if (traded) return Fail() << "FOK traded and then was cancelled";
        if (available_before >= a.original) {
          return Fail() << "FOK killed although " << available_before
                        << " was available at acceptable prices (needed " << a.original << ')';
        }
      }
      stats_.cancelled_qty += c->cancelled_qty;
      a.remaining = 0;
      finished = true;
    } else {
      return Fail() << "unexpected event while matching order " << a.id << ": " << event;
    }
  }

  // "Did it stop too early?": nothing acceptable may remain on the other side.
  if (!finished && a.remaining > 0 && acceptable_qty(a) > 0 && a.type != OrderType::FillOrKill) {
    return Fail() << "order " << a.id << " stopped matching with " << a.remaining
                  << " open while acceptable liquidity remained";
  }
  if (finished && a.type != OrderType::FillOrKill && acceptable_qty(a) > 0) {
    return Fail() << "order " << a.id << " was cancelled while acceptable liquidity remained";
  }

  if (a.remaining > 0) {
    if (a.type != OrderType::Limit) {
      return Fail() << a.type << " order " << a.id << " has " << a.remaining
                    << " open but was neither filled nor cancelled";
    }
    insert(LedgerOrder{
        .id = a.id, .client = a.client, .side = a.side, .price = a.price, .qty = a.remaining});
    ++stats_.rested;
  }
  return {};
}

// ---- cancel
// ---------------------------------------------------------------------------------------

std::string Ledger::process_cancel(const CancelOrder& cancel, std::span<const Event> events) {
  const LedgerOrder* order = find(cancel.id);
  if (order == nullptr) {
    ++stats_.rejected;
    return expect_reject(cancel.id, RejectReason::UnknownId, events);
  }
  const Event expected = OrderCancelled{
      .id = cancel.id, .cancelled_qty = order->qty, .reason = CancelReason::UserRequested};
  if (events.empty() || events[0] != expected) {
    return Fail() << "cancel must start with " << expected << ", got:\n" << describe(events);
  }
  for (const Event& event : events.subspan(1)) {
    if (!as<LevelUpdate>(event)) return Fail() << "unexpected event after cancel: " << event;
  }
  stats_.cancelled_qty += order->qty;
  erase(cancel.id);
  return {};
}

// ---- modify
// ---------------------------------------------------------------------------------------

std::string Ledger::process_modify(const ModifyOrder& modify, std::span<const Event> events) {
  const LedgerOrder* order = find(modify.id);
  std::optional<RejectReason> reason;
  if (order == nullptr) {
    reason = RejectReason::UnknownId;
  } else if (modify.new_qty == 0) {
    reason = RejectReason::InvalidQty;
  } else if (modify.new_price <= 0) {
    reason = RejectReason::InvalidPrice;
  }
  if (reason) {
    ++stats_.rejected;
    return expect_reject(modify.id, *reason, events);
  }

  const bool keeps = modify.new_price == order->price && modify.new_qty <= order->qty;
  const Event expected = OrderModified{.id = modify.id,
                                       .new_price = modify.new_price,
                                       .new_qty = modify.new_qty,
                                       .kept_priority = keeps};
  if (events.empty() || events[0] != expected) {
    return Fail() << "modify must start with " << expected << ", got:\n" << describe(events);
  }
  ++stats_.modifies;

  if (keeps) {
    for (const Event& event : events.subspan(1)) {
      if (!as<LevelUpdate>(event)) return Fail() << "unexpected event after modify: " << event;
    }
    live_.at(modify.id).qty = modify.new_qty;
    return {};
  }

  const LedgerOrder old = *order;
  erase(modify.id);
  return process_aggressor(Aggressor{.id = old.id,
                                     .client = old.client,
                                     .side = old.side,
                                     .type = OrderType::Limit,
                                     .price = modify.new_price,
                                     .original = modify.new_qty,
                                     .remaining = modify.new_qty},
                           events.subspan(1));
}

// ---- cross-checks
// --------------------------------------------------------------------------------

std::string Ledger::check_level_updates(std::span<const Event> events, const LevelTotals& before,
                                        const LevelTotals& after) const {
  std::map<LevelKey, std::uint64_t> last;
  for (const Event& event : events) {
    if (const auto* u = as<LevelUpdate>(event)) last[{u->side, u->price}] = u->total_qty;
  }
  const auto total_in = [](const LevelTotals& totals, const LevelKey& key) -> std::uint64_t {
    const auto it = totals.find(key);
    return it == totals.end() ? 0 : it->second.qty;
  };
  for (const auto& [key, total] : last) {
    if (total != total_in(after, key)) {
      return Fail() << "last LevelUpdate for " << key.first << ' ' << key.second << " says "
                    << total << " but the level now holds " << total_in(after, key);
    }
  }
  // Every level whose qty changed must have been announced.
  auto check_changed = [&](const LevelTotals& totals) -> std::string {
    for (const auto& [key, level] : totals) {
      if (total_in(before, key) != total_in(after, key) && !last.contains(key)) {
        return Fail() << "level " << key.first << ' ' << key.second << " changed from "
                      << total_in(before, key) << " to " << total_in(after, key)
                      << " without a LevelUpdate";
      }
    }
    return {};
  };
  if (std::string error = check_changed(before); !error.empty()) return error;
  return check_changed(after);
}

std::string Ledger::check_book(const book::OrderBook& book, const LevelTotals& totals) const {
  if (book.order_count() != live_.size()) {
    return Fail() << "book.order_count() = " << book.order_count() << " but " << live_.size()
                  << " orders should be resting";
  }
  for (const auto& [id, expected] : live_) {
    const book::RestingOrder* actual = book.find(id);
    const book::RestingOrder want{.id = expected.id,
                                  .client = expected.client,
                                  .side = expected.side,
                                  .price = expected.price,
                                  .qty = expected.qty};
    if (actual == nullptr) return Fail() << "book.find(" << id << ") is null, expected " << want;
    if (!(*actual == want))
      return Fail() << "book.find(" << id << ") = " << *actual << ", expected " << want;
  }

  std::vector<book::LevelView> levels(book.order_count() + 1);
  for (const Side side : {Side::Buy, Side::Sell}) {
    // Expected levels, best first.
    std::vector<book::LevelView> want;
    for (const auto& [key, level] : totals) {
      if (key.first == side) {
        want.push_back({.price = key.second, .total_qty = level.qty, .order_count = level.count});
      }
    }
    if (side == Side::Buy) std::reverse(want.begin(), want.end());

    const std::size_t n = book.depth(side, levels);
    const std::span<const book::LevelView> got(levels.data(), std::min(n, levels.size()));
    if (n != want.size() || !std::equal(want.begin(), want.end(), got.begin())) {
      return Fail() << side << " depth differs.\nexpected:\n"
                    << describe(want) << "book.depth():\n"
                    << describe(got);
    }

    // Truncation: asking for one level returns at most one, the best.
    std::array<book::LevelView, 1> one{};
    const std::size_t m = book.depth(side, one);
    if (m != std::min<std::size_t>(1, want.size()) || (m == 1 && !(one[0] == want[0]))) {
      return Fail() << side << " depth with a 1-level buffer returned " << m << " levels";
    }

    const std::optional<Price> best = book.best_price(side);
    const book::RestingOrder* front = book.front(side);
    if (want.empty()) {
      if (best || front) return Fail() << side << " side is empty but best_price/front are set";
      continue;
    }
    if (best != want[0].price) return Fail() << side << " best_price differs from depth[0]";
    if (front == nullptr || front->side != side || front->price != want[0].price ||
        book.find(front->id) == nullptr) {
      return Fail() << side << " front() is not an order at the best price";
    }
  }

  const auto bid = book.best_price(Side::Buy);
  const auto ask = book.best_price(Side::Sell);
  if (bid && ask && *bid >= *ask) return Fail() << "book is crossed: " << *bid << " >= " << *ask;
  return {};
}

}  // namespace lob::testing
