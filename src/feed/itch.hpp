#pragma once
// NASDAQ TotalView-ITCH 5.0 (binary, big-endian). Spec:
// https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHspecification.pdf

#include <cstddef>
#include <cstdint>
#include <span>

#include "feed/feed_event.hpp"

namespace lob::feed {

/// Parses ONE ITCH message (without its 2-byte length prefix) into `out`.
///   'A', 'F' add order        -> FeedAdd
///   'E', 'C' order executed   -> FeedReduce{is_execution = true}
///   'X' order cancel          -> FeedReduce{is_execution = false}
///   'D' order delete          -> FeedDelete
///   'U' order replace         -> FeedReplace
///   any other known type      -> Ignored
/// `stock_locate` receives the message's instrument index so the caller can route it to
/// the right book. Short buffers, unknown types or an add whose side is not 'B' or 'S' ->
/// Malformed. Bytes past the message's own fields are not read. `out` is written only on Ok and
/// `stock_locate` only on Ok or Ignored. Prices are in the feed's units of 1/10000 dollar.
ParseStatus parse_itch_message(std::span<const std::byte> message, FeedEvent& out,
                               std::uint16_t& stock_locate);

}  // namespace lob::feed
