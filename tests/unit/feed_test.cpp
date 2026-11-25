#include <doctest/doctest.h>

#include <variant>

#include "feed/itch.hpp"
#include "feed/lobster.hpp"

using namespace lob::feed;

// M4 adds parser tests and golden replays.
TEST_CASE("feed: FeedEvent holds each kind of book change") {
  FeedEvent event = FeedAdd{.id = 1, .side = lob::Side::Buy, .price = 100, .qty = 5};
  CHECK(std::holds_alternative<FeedAdd>(event));
  event = FeedDelete{.id = 1};
  CHECK(std::holds_alternative<FeedDelete>(event));
}
