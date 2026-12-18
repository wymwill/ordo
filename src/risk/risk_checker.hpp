#pragma once
// Pre-trade risk checks, applied to every NewOrder before it reaches the engine.

#include <cstdint>
#include <optional>
#include <vector>

#include "book/id_index.hpp"
#include "core/types.hpp"
#include "matching/commands.hpp"

namespace lob::risk {

struct RiskLimits {
  Qty max_order_qty{};              ///< Largest single order allowed.
  std::int64_t max_abs_position{};  ///< |net position| a client may reach, in lots.
  Price price_band_ticks{};  ///< Max distance of a limit price from the reference price; >= 0.
};

enum class RiskVerdict : std::uint8_t {
  Accept,
  OrderTooLarge,
  PositionLimit,
  OutsidePriceBand,
};

/// Holds each client's net position in an array, found through a flat hash index. check() never
/// allocates; on_fill() only when the number of distinct clients outgrows its reserved room.
/// Not synchronized: use it from one thread.
class RiskChecker {
 public:
  explicit RiskChecker(RiskLimits limits);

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
  RiskLimits limits_;
  book::IdIndex slots_;                  ///< client id -> index into positions_
  std::vector<std::int64_t> positions_;  ///< net position, in lots
};

}  // namespace lob::risk
