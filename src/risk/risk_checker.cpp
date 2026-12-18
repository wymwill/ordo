#include "risk/risk_checker.hpp"

namespace lob::risk {
namespace {

constexpr std::size_t kReservedClients = 1024;

/// |a - b| without signed overflow: prices come from clients and may be anything.
[[nodiscard]] std::uint64_t distance(Price a, Price b) noexcept {
  const auto ua = static_cast<std::uint64_t>(a);
  const auto ub = static_cast<std::uint64_t>(b);
  return a > b ? ua - ub : ub - ua;
}

[[nodiscard]] std::int64_t signed_qty(Side side, Qty qty) noexcept {
  return side == Side::Buy ? std::int64_t{qty} : -std::int64_t{qty};
}

}  // namespace

RiskChecker::RiskChecker(RiskLimits limits) : limits_(limits), slots_(kReservedClients) {
  positions_.reserve(kReservedClients);
}

RiskVerdict RiskChecker::check(const matching::NewOrder& order,
                               std::optional<Price> reference_price) const {
  if (order.qty > limits_.max_order_qty) return RiskVerdict::OrderTooLarge;

  const std::int64_t worst_case = position(order.client) + signed_qty(order.side, order.qty);
  if (worst_case > limits_.max_abs_position || worst_case < -limits_.max_abs_position) {
    return RiskVerdict::PositionLimit;
  }

  if (order.type != matching::OrderType::Market && reference_price.has_value() &&
      distance(order.price, *reference_price) >
          static_cast<std::uint64_t>(limits_.price_band_ticks)) {
    return RiskVerdict::OutsidePriceBand;
  }
  return RiskVerdict::Accept;
}

void RiskChecker::on_fill(ClientId client, Side side, Qty qty) {
  book::IdIndex::Slot slot = slots_.find(client);
  if (slot == book::IdIndex::kNoSlot) {
    slot = static_cast<book::IdIndex::Slot>(positions_.size());
    positions_.push_back(0);
    slots_.insert(client, slot);
  }
  positions_[slot] += signed_qty(side, qty);
}

std::int64_t RiskChecker::position(ClientId client) const {
  const book::IdIndex::Slot slot = slots_.find(client);
  return slot == book::IdIndex::kNoSlot ? 0 : positions_[slot];
}

}  // namespace lob::risk
