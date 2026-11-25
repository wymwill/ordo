#include "feed/feed_event.hpp"

namespace lob::feed {

bool apply(const FeedEvent& /*event*/, book::OrderBook& /*book*/) {
  return false;  // TODO(me) M4
}

}  // namespace lob::feed
