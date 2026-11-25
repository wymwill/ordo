#include "printing.hpp"

#include <sstream>
#include <variant>

namespace lob {
std::ostream& operator<<(std::ostream& os, Side side) {
  return os << (side == Side::Buy ? "Buy" : "Sell");
}
}  // namespace lob

namespace lob::book {
std::ostream& operator<<(std::ostream& os, const RestingOrder& o) {
  return os << "RestingOrder{id=" << o.id << " client=" << o.client << ' ' << o.side << ' ' << o.qty
            << '@' << o.price << '}';
}
std::ostream& operator<<(std::ostream& os, const LevelView& l) {
  return os << "Level{" << l.total_qty << '@' << l.price << " orders=" << l.order_count << '}';
}
}  // namespace lob::book

namespace lob::matching {
std::ostream& operator<<(std::ostream& os, OrderType type) {
  switch (type) {
    case OrderType::Limit:
      return os << "Limit";
    case OrderType::Market:
      return os << "Market";
    case OrderType::ImmediateOrCancel:
      return os << "IOC";
    case OrderType::FillOrKill:
      return os << "FOK";
  }
  return os << "OrderType(" << static_cast<int>(type) << ')';
}
std::ostream& operator<<(std::ostream& os, RejectReason reason) {
  switch (reason) {
    case RejectReason::InvalidQty:
      return os << "InvalidQty";
    case RejectReason::InvalidPrice:
      return os << "InvalidPrice";
    case RejectReason::DuplicateId:
      return os << "DuplicateId";
    case RejectReason::UnknownId:
      return os << "UnknownId";
  }
  return os << "RejectReason(" << static_cast<int>(reason) << ')';
}
std::ostream& operator<<(std::ostream& os, CancelReason reason) {
  switch (reason) {
    case CancelReason::UserRequested:
      return os << "UserRequested";
    case CancelReason::IocRemainder:
      return os << "IocRemainder";
    case CancelReason::MarketNoLiquidity:
      return os << "MarketNoLiquidity";
    case CancelReason::FokNotFillable:
      return os << "FokNotFillable";
  }
  return os << "CancelReason(" << static_cast<int>(reason) << ')';
}

std::ostream& operator<<(std::ostream& os, const NewOrder& c) {
  os << "NewOrder{id=" << c.id << " client=" << c.client << ' ' << c.type << ' ' << c.side << ' '
     << c.qty;
  if (c.type != OrderType::Market) os << '@' << c.price;
  return os << '}';
}
std::ostream& operator<<(std::ostream& os, const CancelOrder& c) {
  return os << "Cancel{id=" << c.id << '}';
}
std::ostream& operator<<(std::ostream& os, const ModifyOrder& c) {
  return os << "Modify{id=" << c.id << " -> " << c.new_qty << '@' << c.new_price << '}';
}
std::ostream& operator<<(std::ostream& os, const Command& c) {
  std::visit([&os](const auto& x) { os << x; }, c);
  return os;
}

std::ostream& operator<<(std::ostream& os, const OrderAccepted& e) {
  return os << "Accepted{id=" << e.id << '}';
}
std::ostream& operator<<(std::ostream& os, const OrderRejected& e) {
  return os << "Rejected{id=" << e.id << ' ' << e.reason << '}';
}
std::ostream& operator<<(std::ostream& os, const Trade& e) {
  return os << "Trade{aggr=" << e.aggressor_id << " rest=" << e.resting_id << ' '
            << e.aggressor_side << ' ' << e.qty << '@' << e.price << '}';
}
std::ostream& operator<<(std::ostream& os, const OrderCancelled& e) {
  return os << "Cancelled{id=" << e.id << " qty=" << e.cancelled_qty << ' ' << e.reason << '}';
}
std::ostream& operator<<(std::ostream& os, const OrderModified& e) {
  return os << "Modified{id=" << e.id << " -> " << e.new_qty << '@' << e.new_price
            << (e.kept_priority ? " kept priority" : " lost priority") << '}';
}
std::ostream& operator<<(std::ostream& os, const LevelUpdate& e) {
  return os << "LevelUpdate{" << e.side << ' ' << e.price << " total=" << e.total_qty << '}';
}
std::ostream& operator<<(std::ostream& os, const Event& e) {
  std::visit([&os](const auto& x) { os << x; }, e);
  return os;
}
}  // namespace lob::matching

namespace lob::testing {

std::string describe(std::span<const matching::Event> events) {
  if (events.empty()) return "  (none)\n";
  std::ostringstream os;
  for (std::size_t i = 0; i < events.size(); ++i) os << "  " << i << ": " << events[i] << '\n';
  return os.str();
}

std::string describe(std::span<const book::LevelView> levels) {
  if (levels.empty()) return "  (empty)\n";
  std::ostringstream os;
  for (const auto& level : levels) os << "  " << level << '\n';
  return os.str();
}

}  // namespace lob::testing
