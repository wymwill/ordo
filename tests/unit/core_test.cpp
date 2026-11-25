#include <doctest/doctest.h>

#include <type_traits>

#include "core/module.hpp"
#include "core/types.hpp"

TEST_CASE("core: module links") { CHECK(lob::core::module_name() == "core"); }

TEST_CASE("core: prices are integer ticks") {
  static_assert(std::is_integral_v<lob::Price>, "prices must never be floating point");
  static_assert(std::is_signed_v<lob::Price>, "price differences must be representable");
}

TEST_CASE("core: opposite side") {
  CHECK(lob::opposite(lob::Side::Buy) == lob::Side::Sell);
  CHECK(lob::opposite(lob::Side::Sell) == lob::Side::Buy);
  static_assert(lob::opposite(lob::opposite(lob::Side::Buy)) == lob::Side::Buy);
}
