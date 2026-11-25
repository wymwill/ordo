#pragma once
// LOBSTER message files (https://lobsterdata.com/info/DataStructure.php).

#include <string_view>

#include "feed/feed_event.hpp"

namespace lob::feed {

/// Parses one CSV line "Time,Type,OrderID,Size,Price,Direction" into `out`.
///   Type 1 submit         -> FeedAdd
///   Type 2 partial cancel -> FeedReduce{is_execution = false}
///   Type 3 full delete    -> FeedDelete
///   Type 4 visible exec   -> FeedReduce{is_execution = true}
///   Type 5 hidden exec, 6 cross trade, 7 halt -> Ignored
/// Price is dollars x 10000, already integer ticks. Direction 1 = Buy, -1 = Sell.
/// Anything else (wrong field count, non-numeric, unknown type) -> Malformed.
ParseStatus parse_lobster_line(std::string_view line, FeedEvent& out);

}  // namespace lob::feed
