#pragma once
// Normalized book changes from an EXTERNAL venue's data (NASDAQ ITCH, LOBSTER).
// That venue already did the matching, so a feed only tells us how its book changed; we
// apply the changes to our own OrderBook and compare the result (golden replay).

#include <cstdint>
#include <variant>

#include "book/order_book.hpp"
#include "core/types.hpp"

namespace lob::feed {

struct FeedAdd {
  OrderId id{};
  Side side{};
  Price price{};
  Qty qty{};
};

/// Part of an order went away: an execution, or a partial cancel.
struct FeedReduce {
  OrderId id{};
  Qty qty{};  ///< Amount removed (not the new remaining qty).
  bool is_execution{};
};

struct FeedDelete {
  OrderId id{};
};

/// ITCH "U": the old order is gone and a new one takes its place (loses priority).
struct FeedReplace {
  OrderId old_id{};
  OrderId new_id{};
  Price price{};
  Qty qty{};
};

using FeedEvent = std::variant<FeedAdd, FeedReduce, FeedDelete, FeedReplace>;

enum class ParseStatus : std::uint8_t {
  Ok,         ///< `out` holds one event to apply.
  Ignored,    ///< Valid message that does not change the book (trades of hidden orders, etc.).
  Malformed,  ///< Could not be parsed; count it and continue.
};

/// Applies one event to `book`.
///   Add     -> book.add (client = 0)
///   Reduce  -> book.reduce; reducing by the full remaining qty removes the order
///   Delete  -> book.remove
///   Replace -> remove old, add new_id at the BACK of the queue at the new price/qty, on the
///              old order's side
/// Returns false and changes nothing if it is inconsistent with the book (unknown id,
/// duplicate id, zero qty, reduce larger than the remaining qty, Replace onto an id that is
/// already resting).
bool apply(const FeedEvent& event, book::OrderBook& book);

}  // namespace lob::feed
