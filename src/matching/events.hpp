#pragma once
// Engine OUTPUTS. The engine reports everything that happened as a sequence of events;
// market data, trade reports and tests are all built from this one stream.

#include <cstdint>
#include <variant>
#include <vector>

#include "core/types.hpp"

namespace lob::matching {

enum class RejectReason : std::uint8_t {
  InvalidQty,    ///< qty == 0
  InvalidPrice,  ///< price <= 0 on an order type that uses a price
  DuplicateId,   ///< a resting order already has this id
  UnknownId,     ///< cancel/modify of an id that is not resting
};

enum class CancelReason : std::uint8_t {
  UserRequested,      ///< CancelOrder
  IocRemainder,       ///< ImmediateOrCancel left qty after matching
  MarketNoLiquidity,  ///< Market order left qty after the opposite side ran out
  FokNotFillable,     ///< FillOrKill could not be filled completely; nothing traded
};

/// A NewOrder passed validation. Always the first event for that order.
struct OrderAccepted {
  OrderId id{};
  bool operator==(const OrderAccepted&) const = default;
};

/// A command failed validation. Nothing else is emitted for that command.
struct OrderRejected {
  OrderId id{};
  RejectReason reason{};
  bool operator==(const OrderRejected&) const = default;
};

/// One fill between the incoming (aggressor) order and one resting order.
struct Trade {
  OrderId aggressor_id{};
  OrderId resting_id{};
  Side aggressor_side{};
  Price price{};  ///< Always the RESTING order's price.
  Qty qty{};
  bool operator==(const Trade&) const = default;
};

/// An order (or its remainder) left the system without trading.
struct OrderCancelled {
  OrderId id{};
  Qty cancelled_qty{};
  CancelReason reason{};
  bool operator==(const OrderCancelled&) const = default;
};

/// A ModifyOrder was applied.
struct OrderModified {
  OrderId id{};
  Price new_price{};
  Qty new_qty{};
  bool kept_priority{};  ///< true iff the order kept its place in the queue
  bool operator==(const OrderModified&) const = default;
};

/// The aggregated qty at one price level changed. total_qty == 0 means the level is gone.
struct LevelUpdate {
  Side side{};
  Price price{};
  std::uint64_t total_qty{};
  bool operator==(const LevelUpdate&) const = default;
};

using Event =
    std::variant<OrderAccepted, OrderRejected, Trade, OrderCancelled, OrderModified, LevelUpdate>;

/// Where the engine sends events. A virtual call per event is the simple choice for now;
/// measuring its cost against a template parameter is a possible experiment.
class EventSink {
 public:
  virtual ~EventSink() = default;
  virtual void on_event(const Event& event) = 0;
};

/// Keeps every event in a vector. For tests, replay and debugging; allocates, so never
/// on the hot path.
class RecordingSink final : public EventSink {
 public:
  void on_event(const Event& event) override { events.push_back(event); }
  std::vector<Event> events;
};

}  // namespace lob::matching
