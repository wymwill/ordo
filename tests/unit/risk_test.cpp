#include <doctest/doctest.h>

#include "risk/risk_checker.hpp"

// M6 adds the real tests.
TEST_CASE("risk: a client that never traded is flat") {
  const lob::risk::RiskChecker checker{lob::risk::RiskLimits{
      .max_order_qty = 1000, .max_abs_position = 10'000, .price_band_ticks = 100}};
  CHECK(checker.position(7) == 0);
}
