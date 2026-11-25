#pragma once
// Fundamental vocabulary types shared by every module. See docs/adr/0002-integer-tick-prices.md.

#include <cstdint>

namespace lob {

/// Price in integer ticks. Never a floating-point value: 1 tick = the instrument's minimum
/// price increment. Signed so that price differences (spreads, bands) are natural.
using Price = std::int64_t;

/// Quantity in lots/shares. Unsigned 32-bit is enough for any single order on real venues.
using Qty = std::uint32_t;

/// Exchange-assigned order identifier, unique for the lifetime of a session.
using OrderId = std::uint64_t;

/// Nanoseconds since an arbitrary epoch (the clock module will define which).
using Timestamp = std::uint64_t;

enum class Side : std::uint8_t { Buy, Sell };

/// The side an incoming order trades against.
[[nodiscard]] constexpr Side opposite(Side s) noexcept {
  return s == Side::Buy ? Side::Sell : Side::Buy;
}

}  // namespace lob
