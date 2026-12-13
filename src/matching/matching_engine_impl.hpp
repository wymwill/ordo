#pragma once
// Member definitions of BasicMatchingEngine. Included by matching_engine.hpp only.

#include <algorithm>
#include <cassert>
#include <type_traits>
#include <variant>

namespace lob::matching {

namespace detail {

inline bool acceptable(Side aggressor, OrderType type, Price limit, Price resting) {
  if (type == OrderType::Market) return true;
  return aggressor == Side::Buy ? resting <= limit : resting >= limit;
}

}  // namespace detail

template <EventSinkFor Sink>
void BasicMatchingEngine<Sink>::apply(const Command& command) {
  std::visit(
      [this](const auto& cmd) {
        using T = std::decay_t<decltype(cmd)>;
        if constexpr (std::is_same_v<T, NewOrder>) {
          on_new(cmd);
        } else if constexpr (std::is_same_v<T, CancelOrder>) {
          on_cancel(cmd);
        } else {
          static_assert(std::is_same_v<T, ModifyOrder>);
          on_modify(cmd);
        }
      },
      command);

  assert(book_.check_invariants());
  assert(!is_crossed());
}

template <EventSinkFor Sink>
bool BasicMatchingEngine<Sink>::is_crossed() const {
  const auto bid = book_.best_price(Side::Buy);
  const auto ask = book_.best_price(Side::Sell);
  return bid && ask && *bid >= *ask;
}

template <EventSinkFor Sink>
void BasicMatchingEngine<Sink>::on_new(const NewOrder& order) {
  if (order.qty == 0) {
    sink_.on_event(OrderRejected{.id = order.id, .reason = RejectReason::InvalidQty});
    return;
  }
  if (order.type != OrderType::Market && order.price <= 0) {
    sink_.on_event(OrderRejected{.id = order.id, .reason = RejectReason::InvalidPrice});
    return;
  }
  if (book_.find(order.id) != nullptr) {
    sink_.on_event(OrderRejected{.id = order.id, .reason = RejectReason::DuplicateId});
    return;
  }
  sink_.on_event(OrderAccepted{.id = order.id});

  if (order.type == OrderType::FillOrKill) {
    std::uint64_t available = 0;
    book_.for_each_level(opposite(order.side), [&](const book::LevelView& level) {
      if (!detail::acceptable(order.side, order.type, order.price, level.price)) return false;
      available += level.total_qty;
      return available < order.qty;
    });
    if (available < order.qty) {
      sink_.on_event(OrderCancelled{
          .id = order.id, .cancelled_qty = order.qty, .reason = CancelReason::FokNotFillable});
      return;
    }
  }

  match_and_rest(order.id, order.client, order.side, order.type, order.price, order.qty);
}

template <EventSinkFor Sink>
void BasicMatchingEngine<Sink>::match_and_rest(OrderId id, ClientId client, Side side,
                                               OrderType type, Price price, Qty qty) {
  const Side other = opposite(side);
  Qty remaining = qty;

  while (remaining > 0) {
    const book::RestingOrder* resting = book_.front(other);
    if (resting == nullptr || !detail::acceptable(side, type, price, resting->price)) break;

    const OrderId resting_id = resting->id;
    const Price trade_price = resting->price;
    const Qty fill = std::min(remaining, resting->qty);

    sink_.on_event(Trade{.aggressor_id = id,
                         .resting_id = resting_id,
                         .aggressor_side = side,
                         .price = trade_price,
                         .qty = fill});
    book_.reduce(resting_id, fill);
    sink_.on_event(LevelUpdate{
        .side = other, .price = trade_price, .total_qty = book_.level_qty(other, trade_price)});
    remaining -= fill;
  }

  if (remaining == 0) return;

  switch (type) {
    case OrderType::Limit:
      book_.add(book::RestingOrder{
          .id = id, .client = client, .side = side, .price = price, .qty = remaining});
      sink_.on_event(
          LevelUpdate{.side = side, .price = price, .total_qty = book_.level_qty(side, price)});
      break;
    case OrderType::ImmediateOrCancel:
      sink_.on_event(OrderCancelled{
          .id = id, .cancelled_qty = remaining, .reason = CancelReason::IocRemainder});
      break;
    case OrderType::Market:
      sink_.on_event(OrderCancelled{
          .id = id, .cancelled_qty = remaining, .reason = CancelReason::MarketNoLiquidity});
      break;
    case OrderType::FillOrKill:
      assert(false && "FOK availability is checked before matching");
      break;
  }
}

template <EventSinkFor Sink>
void BasicMatchingEngine<Sink>::on_cancel(const CancelOrder& cancel) {
  const book::RestingOrder* resting = book_.find(cancel.id);
  if (resting == nullptr) {
    sink_.on_event(OrderRejected{.id = cancel.id, .reason = RejectReason::UnknownId});
    return;
  }
  const book::RestingOrder copy = *resting;
  book_.remove(cancel.id);
  sink_.on_event(OrderCancelled{
      .id = copy.id, .cancelled_qty = copy.qty, .reason = CancelReason::UserRequested});
  sink_.on_event(LevelUpdate{
      .side = copy.side, .price = copy.price, .total_qty = book_.level_qty(copy.side, copy.price)});
}

template <EventSinkFor Sink>
void BasicMatchingEngine<Sink>::on_modify(const ModifyOrder& modify) {
  const book::RestingOrder* resting = book_.find(modify.id);
  RejectReason reason{};
  bool rejected = true;
  if (resting == nullptr) {
    reason = RejectReason::UnknownId;
  } else if (modify.new_qty == 0) {
    reason = RejectReason::InvalidQty;
  } else if (modify.new_price <= 0) {
    reason = RejectReason::InvalidPrice;
  } else {
    rejected = false;
  }
  if (rejected) {
    sink_.on_event(OrderRejected{.id = modify.id, .reason = reason});
    return;
  }

  const book::RestingOrder old = *resting;

  if (modify.new_price == old.price && modify.new_qty <= old.qty) {
    sink_.on_event(OrderModified{
        .id = old.id, .new_price = old.price, .new_qty = modify.new_qty, .kept_priority = true});
    if (modify.new_qty < old.qty) {
      book_.reduce(old.id, old.qty - modify.new_qty);
      sink_.on_event(LevelUpdate{
          .side = old.side, .price = old.price, .total_qty = book_.level_qty(old.side, old.price)});
    }
    return;
  }

  sink_.on_event(OrderModified{.id = old.id,
                               .new_price = modify.new_price,
                               .new_qty = modify.new_qty,
                               .kept_priority = false});
  book_.remove(old.id);
  sink_.on_event(LevelUpdate{
      .side = old.side, .price = old.price, .total_qty = book_.level_qty(old.side, old.price)});
  match_and_rest(old.id, old.client, old.side, OrderType::Limit, modify.new_price, modify.new_qty);
}

}  // namespace lob::matching
