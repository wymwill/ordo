#pragma once
// Human-readable output for commands, events and book views, so a failing test prints
// "Trade{aggr=2 rest=1 Buy 5@100}" instead of a wall of bytes. Test-only code.

#include <ostream>
#include <span>
#include <string>

#include "book/order_book.hpp"
#include "matching/commands.hpp"
#include "matching/events.hpp"

namespace lob {
std::ostream& operator<<(std::ostream& os, Side side);
}  // namespace lob

namespace lob::book {
std::ostream& operator<<(std::ostream& os, const RestingOrder& order);
std::ostream& operator<<(std::ostream& os, const LevelView& level);
}  // namespace lob::book

namespace lob::matching {
std::ostream& operator<<(std::ostream& os, OrderType type);
std::ostream& operator<<(std::ostream& os, RejectReason reason);
std::ostream& operator<<(std::ostream& os, CancelReason reason);

std::ostream& operator<<(std::ostream& os, const NewOrder& c);
std::ostream& operator<<(std::ostream& os, const CancelOrder& c);
std::ostream& operator<<(std::ostream& os, const ModifyOrder& c);
std::ostream& operator<<(std::ostream& os, const Command& c);

std::ostream& operator<<(std::ostream& os, const OrderAccepted& e);
std::ostream& operator<<(std::ostream& os, const OrderRejected& e);
std::ostream& operator<<(std::ostream& os, const Trade& e);
std::ostream& operator<<(std::ostream& os, const OrderCancelled& e);
std::ostream& operator<<(std::ostream& os, const OrderModified& e);
std::ostream& operator<<(std::ostream& os, const LevelUpdate& e);
std::ostream& operator<<(std::ostream& os, const Event& e);
}  // namespace lob::matching

namespace lob::testing {

/// One event per line, numbered. "(none)" for an empty list.
std::string describe(std::span<const matching::Event> events);

/// One level per line, best first.
std::string describe(std::span<const book::LevelView> levels);

}  // namespace lob::testing
