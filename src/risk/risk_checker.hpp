#pragma once
// Pre-trade risk (M6): runs on every NewOrder BEFORE it reaches the engine. It must be cheap,
// because it sits on the critical path of every order; M6 measures exactly how cheap.

#include <cstdint>
#include <optional>

#include "core/types.hpp"
#include "matching/commands.hpp"

namespace lob::risk {

struct RiskLimits {
  Qty max_order_qty{};              ///< Largest single order allowed.
  std::int64_t max_abs_position{};  ///< |net position| a client may reach, in lots.
  Price price_band_ticks{};         ///< Max distance of a limit price from the reference price.
};

enum class RiskVerdict : std::uint8_t {
  Accept,
  OrderTooLarge,
  PositionLimit,
  OutsidePriceBand,
};

class RiskChecker {
 public:
  explicit RiskChecker(RiskLimits limits) : limits_(limits) {}

  /// Rules, checked in this order; the first failure is returned:
  ///   1. order.qty > max_order_qty                                        -> OrderTooLarge
  ///   2. worst case position: current position + qty (Buy) or - qty (Sell)
  ///      has |value| > max_abs_position                                  -> PositionLimit
  ///   3. type is not Market, reference_price is present, and
  ///      |order.price - *reference_price| > price_band_ticks              -> OutsidePriceBand
  /// Otherwise Accept. No reference price (e.g. empty book) skips rule 3.
  [[nodiscard]] RiskVerdict check(const matching::NewOrder& order,
                                  std::optional<Price> reference_price) const;

  /// Updates `client`'s net position after one of its orders traded: +qty for Buy, -qty Sell.
  void on_fill(ClientId client, Side side, Qty qty);

  /// Current net position of `client` (0 if never traded).
  [[nodiscard]] std::int64_t position(ClientId client) const;

 private:
  [[maybe_unused]] RiskLimits limits_;  // TODO(me): drop [[maybe_unused]] once used
  // TODO(me) M6: per-client positions.
};

}  // namespace lob::risk
