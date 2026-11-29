#include "reference_engine.hpp"

#include <algorithm>
#include <iterator>
#include <type_traits>

namespace lob::testing {

using namespace matching;

namespace {

bool crosses(Side aggressor, OrderType type, Price limit, Price resting) {
  if (type == OrderType::Market) return true;
  if (aggressor == Side::Buy) return resting <= limit;
  return resting >= limit;
}

// Best resting level of the side opposite the aggressor: lowest ask or highest bid.
std::map<Price, std::deque<book::RestingOrder>>::iterator best(
    std::map<Price, std::deque<book::RestingOrder>>& opposite, Side aggressor) {
  if (opposite.empty()) return opposite.end();
  return aggressor == Side::Buy ? opposite.begin() : std::prev(opposite.end());
}

std::uint64_t sum(const std::deque<book::RestingOrder>& queue) {
  std::uint64_t total = 0;
  for (const auto& o : queue) total += o.qty;
  return total;
}

}  // namespace

void ReferenceEngine::apply(const Command& command) {
  std::visit(
      [this](const auto& cmd) {
        using T = std::decay_t<decltype(cmd)>;
        if constexpr (std::is_same_v<T, NewOrder>) {
          on_new(cmd);
        } else if constexpr (std::is_same_v<T, CancelOrder>) {
          on_cancel(cmd);
        } else {
          on_modify(cmd);
        }
      },
      command);
}

std::optional<ReferenceEngine::Found> ReferenceEngine::find(OrderId id) const {
  for (const Side side : {Side::Buy, Side::Sell}) {
    for (const auto& [price, queue] : levels(side)) {
      for (std::size_t i = 0; i < queue.size(); ++i) {
        if (queue[i].id == id) return Found{side, price, i};
      }
    }
  }
  return std::nullopt;
}

std::uint64_t ReferenceEngine::total_at(Side side, Price price) const {
  const auto& side_levels = levels(side);
  const auto it = side_levels.find(price);
  return it == side_levels.end() ? 0 : sum(it->second);
}

Qty ReferenceEngine::sweep(std::map<Price, Queue>& other_levels, OrderId id, Side side,
                           OrderType type, Price limit, Qty qty, std::vector<Event>& out) {
  const Side other = opposite(side);
  while (qty > 0) {
    const auto level = best(other_levels, side);
    if (level == other_levels.end() || !crosses(side, type, limit, level->first)) break;
    Queue& queue = level->second;
    book::RestingOrder& head = queue.front();
    const Qty fill = std::min(qty, head.qty);
    out.push_back(Trade{.aggressor_id = id,
                        .resting_id = head.id,
                        .aggressor_side = side,
                        .price = level->first,
                        .qty = fill});
    head.qty -= fill;
    qty -= fill;
    if (head.qty == 0) queue.pop_front();
    out.push_back(LevelUpdate{.side = other, .price = level->first, .total_qty = sum(queue)});
    if (queue.empty()) other_levels.erase(level);
  }
  return qty;
}

void ReferenceEngine::rest_or_cancel(OrderId id, ClientId client, Side side, OrderType type,
                                     Price price, Qty remaining) {
  if (remaining == 0) return;
  if (type == OrderType::Limit) {
    levels(side)[price].push_back(book::RestingOrder{
        .id = id, .client = client, .side = side, .price = price, .qty = remaining});
    emit(LevelUpdate{.side = side, .price = price, .total_qty = total_at(side, price)});
  } else if (type == OrderType::ImmediateOrCancel) {
    emit(
        OrderCancelled{.id = id, .cancelled_qty = remaining, .reason = CancelReason::IocRemainder});
  } else if (type == OrderType::Market) {
    emit(OrderCancelled{
        .id = id, .cancelled_qty = remaining, .reason = CancelReason::MarketNoLiquidity});
  }
}

void ReferenceEngine::on_new(const NewOrder& order) {
  if (order.qty == 0) {
    emit(OrderRejected{.id = order.id, .reason = RejectReason::InvalidQty});
    return;
  }
  if (order.type != OrderType::Market && order.price <= 0) {
    emit(OrderRejected{.id = order.id, .reason = RejectReason::InvalidPrice});
    return;
  }
  if (find(order.id)) {
    emit(OrderRejected{.id = order.id, .reason = RejectReason::DuplicateId});
    return;
  }
  emit(OrderAccepted{.id = order.id});

  // Fill-or-kill: run the whole match on a scratch copy and keep it only if it filled.
  // (Deliberately a different method from MatchingEngine, which sums levels up front.)
  if (order.type == OrderType::FillOrKill) {
    auto scratch = levels(opposite(order.side));
    std::vector<Event> trial;
    const Qty left =
        sweep(scratch, order.id, order.side, order.type, order.price, order.qty, trial);
    if (left > 0) {
      emit(OrderCancelled{
          .id = order.id, .cancelled_qty = order.qty, .reason = CancelReason::FokNotFillable});
      return;
    }
    levels(opposite(order.side)) = std::move(scratch);
    for (const auto& event : trial) emit(event);
    return;
  }

  std::vector<Event> events;
  const Qty left = sweep(levels(opposite(order.side)), order.id, order.side, order.type,
                         order.price, order.qty, events);
  for (const auto& event : events) emit(event);
  rest_or_cancel(order.id, order.client, order.side, order.type, order.price, left);
}

void ReferenceEngine::on_cancel(const CancelOrder& cancel) {
  const auto where = find(cancel.id);
  if (!where) {
    emit(OrderRejected{.id = cancel.id, .reason = RejectReason::UnknownId});
    return;
  }
  auto& side_levels = levels(where->side);
  Queue& queue = side_levels[where->price];
  const Qty open = queue[where->pos].qty;
  queue.erase(queue.begin() + static_cast<std::ptrdiff_t>(where->pos));
  if (queue.empty()) side_levels.erase(where->price);
  emit(OrderCancelled{
      .id = cancel.id, .cancelled_qty = open, .reason = CancelReason::UserRequested});
  emit(LevelUpdate{.side = where->side,
                   .price = where->price,
                   .total_qty = total_at(where->side, where->price)});
}

void ReferenceEngine::on_modify(const ModifyOrder& modify) {
  const auto where = find(modify.id);
  if (!where) {
    emit(OrderRejected{.id = modify.id, .reason = RejectReason::UnknownId});
    return;
  }
  if (modify.new_qty == 0) {
    emit(OrderRejected{.id = modify.id, .reason = RejectReason::InvalidQty});
    return;
  }
  if (modify.new_price <= 0) {
    emit(OrderRejected{.id = modify.id, .reason = RejectReason::InvalidPrice});
    return;
  }

  auto& side_levels = levels(where->side);
  Queue& queue = side_levels[where->price];
  const book::RestingOrder current = queue[where->pos];

  if (modify.new_price == current.price && modify.new_qty <= current.qty) {
    emit(OrderModified{.id = modify.id,
                       .new_price = modify.new_price,
                       .new_qty = modify.new_qty,
                       .kept_priority = true});
    if (modify.new_qty != current.qty) {
      queue[where->pos].qty = modify.new_qty;
      emit(LevelUpdate{.side = current.side, .price = current.price, .total_qty = sum(queue)});
    }
    return;
  }

  emit(OrderModified{.id = modify.id,
                     .new_price = modify.new_price,
                     .new_qty = modify.new_qty,
                     .kept_priority = false});
  queue.erase(queue.begin() + static_cast<std::ptrdiff_t>(where->pos));
  if (queue.empty()) side_levels.erase(current.price);
  emit(LevelUpdate{.side = current.side,
                   .price = current.price,
                   .total_qty = total_at(current.side, current.price)});

  std::vector<Event> events;
  const Qty left = sweep(levels(opposite(current.side)), current.id, current.side, OrderType::Limit,
                         modify.new_price, modify.new_qty, events);
  for (const auto& event : events) emit(event);
  rest_or_cancel(current.id, current.client, current.side, OrderType::Limit, modify.new_price,
                 left);
}

std::size_t ReferenceEngine::depth(Side side, std::span<book::LevelView> out) const {
  std::vector<book::LevelView> all;
  for (const auto& [price, queue] : levels(side)) {
    all.push_back(book::LevelView{.price = price,
                                  .total_qty = sum(queue),
                                  .order_count = static_cast<std::uint32_t>(queue.size())});
  }
  if (side == Side::Buy) std::reverse(all.begin(), all.end());
  const std::size_t n = std::min(all.size(), out.size());
  std::copy_n(all.begin(), n, out.begin());
  return n;
}

std::size_t ReferenceEngine::order_count() const {
  std::size_t count = 0;
  for (const Side side : {Side::Buy, Side::Sell}) {
    for (const auto& [price, queue] : levels(side)) count += queue.size();
  }
  return count;
}

}  // namespace lob::testing
