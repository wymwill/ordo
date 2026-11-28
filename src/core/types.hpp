#pragma once
// Vocabulary types shared by every module. Prices are integer ticks, never floating point.

#include <cstdint>

namespace lob {

/// Price in integer ticks (1 tick = the instrument's minimum price increment).
/// Never floating point. Signed so differences (spreads, price bands) are natural.
using Price = std::int64_t;

/// Quantity of one order, in lots/shares. Sums over many orders use std::uint64_t.
using Qty = std::uint32_t;

/// Order identifier chosen by the sender. Unique among *resting* orders of one book.
using OrderId = std::uint64_t;

/// Identifies the participant that owns an order (risk limits, self-trade checks).
using ClientId = std::uint32_t;

/// Per-stream message sequence number (journal records, protocol messages).
using SeqNum = std::uint64_t;

/// Nanoseconds from core/clock.hpp. Only differences are meaningful.
using Timestamp = std::uint64_t;

enum class Side : std::uint8_t { Buy, Sell };

/// The side an incoming order trades against.
[[nodiscard]] constexpr Side opposite(Side s) noexcept {
  return s == Side::Buy ? Side::Sell : Side::Buy;
}

}  // namespace lob
