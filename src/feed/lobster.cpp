#include "feed/lobster.hpp"

namespace lob::feed {

ParseStatus parse_lobster_line(std::string_view /*line*/, FeedEvent& /*out*/) {
  return ParseStatus::Malformed;  // TODO(me) M4
}

}  // namespace lob::feed
