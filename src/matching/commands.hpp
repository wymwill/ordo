#pragma once
// Engine INPUTS. Everything that can change engine state is one of these commands, so the
// journal (M5) only has to record a stream of Commands to reproduce state exactly.

#include <cstdint>
#include <variant>

#include "core/types.hpp"

namespace lob::matching {

enum class OrderType : std::uint8_t {
  Limit,              ///< Trade what crosses, rest the remainder at `price`.
  Market,             ///< Trade at any price, cancel the remainder. `price` is ignored.
  ImmediateOrCancel,  ///< Like Limit, but the remainder is cancelled instead of resting.
  FillOrKill,         ///< Fill the full qty at acceptable prices right now, or do nothing.
};

struct NewOrder {
  OrderId id{};
  ClientId client{};
  Side side{};
  OrderType type{};
  Price price{};  ///< Limit price in ticks. Ignored for Market.
  Qty qty{};
};

struct CancelOrder {
  OrderId id{};
};

struct ModifyOrder {
  OrderId id{};
  Price new_price{};
  Qty new_qty{};  ///< New REMAINING qty (not a delta, not the original size).
};

using Command = std::variant<NewOrder, CancelOrder, ModifyOrder>;

}  // namespace lob::matching
