#include "feed/itch.hpp"

namespace lob::feed {

ParseStatus parse_itch_message(std::span<const std::byte> /*message*/, FeedEvent& /*out*/,
                               std::uint16_t& /*stock_locate*/) {
  return ParseStatus::Malformed;  // TODO(me) M4
}

}  // namespace lob::feed
