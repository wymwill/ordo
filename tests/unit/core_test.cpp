#include <doctest/doctest.h>

#include <type_traits>

#include "core/clock.hpp"
#include "core/types.hpp"

TEST_CASE("core: prices are signed integer ticks") {
  static_assert(std::is_integral_v<lob::Price>, "prices must never be floating point");
  static_assert(std::is_signed_v<lob::Price>, "price differences must be representable");
}

TEST_CASE("core: opposite side") {
  CHECK(lob::opposite(lob::Side::Buy) == lob::Side::Sell);
  CHECK(lob::opposite(lob::Side::Sell) == lob::Side::Buy);
  static_assert(lob::opposite(lob::opposite(lob::Side::Buy)) == lob::Side::Buy);
}

TEST_CASE("core: clock never goes backwards") {
  lob::Timestamp previous = lob::now_ns();
  for (int i = 0; i < 1000; ++i) {
    const lob::Timestamp current = lob::now_ns();
    REQUIRE(current >= previous);
    previous = current;
  }
}
