#pragma once
// LOBSTER message files (https://lobsterdata.com/info/DataStructure.php).

#include <string_view>

#include "feed/feed_event.hpp"

namespace lob::feed {

/// Parses one CSV line "Time,Type,OrderID,Size,Price,Direction" into `out`.
///   Type 1 submit         -> FeedAdd
///   Type 2 partial cancel -> FeedReduce{is_execution = false}
///   Type 3 full delete    -> FeedDelete{qty = Size}
///   Type 4 visible exec   -> FeedReduce{is_execution = true}
/// Reduce and delete events also carry the order's side and price.
///   Type 5 hidden exec, 6 cross trade, 7 halt -> Ignored
/// Price is dollars x 10000, already integer ticks. Direction 1 = Buy, -1 = Sell.
/// Time is not used by the book; it only has to be present.
/// One trailing '\r' (Windows line ending) is ignored.
/// Anything else (wrong field count, non-numeric or decimal Size/Price/OrderID, negative Size,
/// direction other than 1/-1, unknown type) -> Malformed. `out` is only written on Ok.
ParseStatus parse_lobster_line(std::string_view line, FeedEvent& out);

}  // namespace lob::feed
