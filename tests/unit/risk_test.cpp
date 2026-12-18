#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_map>

#include "risk/risk_checker.hpp"

using namespace lob;
using namespace lob::risk;
using matching::NewOrder;
using matching::OrderType;

namespace {

constexpr ClientId kAlice = 7;
constexpr ClientId kBob = 8;
constexpr RiskLimits kLimits{
    .max_order_qty = 1000, .max_abs_position = 1500, .price_band_ticks = 100};

NewOrder order(Side side, Qty qty, Price price = 5000, OrderType type = OrderType::Limit) {
  return NewOrder{
      .id = 1, .client = kAlice, .side = side, .type = type, .price = price, .qty = qty};
}

}  // namespace

TEST_SUITE("risk: order size") {
  TEST_CASE("the largest allowed order passes, one lot more does not") {
    const RiskChecker checker{kLimits};
    CHECK(checker.check(order(Side::Buy, 1000), 5000) == RiskVerdict::Accept);
    CHECK(checker.check(order(Side::Buy, 1001), 5000) == RiskVerdict::OrderTooLarge);
    CHECK(checker.check(order(Side::Sell, 1001), 5000) == RiskVerdict::OrderTooLarge);
  }
}

TEST_SUITE("risk: position") {
  TEST_CASE("a client that never traded is flat") {
    const RiskChecker checker{kLimits};
    CHECK(checker.position(kAlice) == 0);
  }

  TEST_CASE("buys add, sells subtract, and the position can go short") {
    RiskChecker checker{kLimits};
    checker.on_fill(kAlice, Side::Buy, 300);
    CHECK(checker.position(kAlice) == 300);
    checker.on_fill(kAlice, Side::Sell, 1000);
    CHECK(checker.position(kAlice) == -700);
  }

  TEST_CASE("clients are independent") {
    RiskChecker checker{kLimits};
    checker.on_fill(kAlice, Side::Buy, 1500);
    checker.on_fill(kBob, Side::Sell, 20);
    CHECK(checker.position(kAlice) == 1500);
    CHECK(checker.position(kBob) == -20);
    NewOrder from_bob = order(Side::Buy, 100);
    from_bob.client = kBob;
    CHECK(checker.check(from_bob, 5000) == RiskVerdict::Accept);
    CHECK(checker.check(order(Side::Buy, 100), 5000) == RiskVerdict::PositionLimit);
  }

  TEST_CASE("a buy may reach the long limit but not pass it") {
    RiskChecker checker{kLimits};
    checker.on_fill(kAlice, Side::Buy, 1000);
    CHECK(checker.check(order(Side::Buy, 500), 5000) == RiskVerdict::Accept);
    CHECK(checker.check(order(Side::Buy, 501), 5000) == RiskVerdict::PositionLimit);
    CHECK(checker.check(order(Side::Sell, 1000), 5000) == RiskVerdict::Accept);
  }

  TEST_CASE("a sell may reach the short limit but not pass it") {
    RiskChecker checker{kLimits};
    checker.on_fill(kAlice, Side::Sell, 1000);
    CHECK(checker.check(order(Side::Sell, 500), 5000) == RiskVerdict::Accept);
    CHECK(checker.check(order(Side::Sell, 501), 5000) == RiskVerdict::PositionLimit);
    CHECK(checker.check(order(Side::Buy, 1000), 5000) == RiskVerdict::Accept);
  }

  TEST_CASE("market orders are held to the position limit too") {
    RiskChecker checker{kLimits};
    checker.on_fill(kAlice, Side::Buy, 1500);
    CHECK(checker.check(order(Side::Buy, 1, 0, OrderType::Market), 5000) ==
          RiskVerdict::PositionLimit);
  }

  TEST_CASE("checking an order does not move the position") {
    RiskChecker checker{kLimits};
    CHECK(checker.check(order(Side::Buy, 1000), 5000) == RiskVerdict::Accept);
    CHECK(checker.check(order(Side::Buy, 1000), 5000) == RiskVerdict::Accept);
    CHECK(checker.position(kAlice) == 0);
  }

  TEST_CASE("positions beyond 32 bits are exact") {
    RiskChecker checker{kLimits};
    constexpr Qty kMax = std::numeric_limits<Qty>::max();
    for (int i = 0; i < 3; ++i) checker.on_fill(kAlice, Side::Sell, kMax);
    CHECK(checker.position(kAlice) == -3 * static_cast<std::int64_t>(kMax));
  }

  TEST_CASE("many clients, including the extreme ids, agree with a map") {
    RiskChecker checker{kLimits};
    std::unordered_map<ClientId, std::int64_t> expected;
    std::uint32_t x = 1;
    for (int i = 0; i < 20'000; ++i) {
      x = x * 1664525U + 1013904223U;
      const std::uint32_t pick = (x >> 8) % 1000;
      const ClientId client = pick == 0   ? 0
                              : pick == 1 ? std::numeric_limits<ClientId>::max()
                                          : pick * 2654435761U;
      const Side side = (x >> 30) % 2 == 0 ? Side::Buy : Side::Sell;
      const Qty qty = 1 + (x >> 4) % 500;
      checker.on_fill(client, side, qty);
      expected[client] += side == Side::Buy ? std::int64_t{qty} : -static_cast<std::int64_t>(qty);
    }
    REQUIRE(expected.size() > 900);
    for (const auto& [client, position] : expected) REQUIRE(checker.position(client) == position);
  }
}

TEST_SUITE("risk: price band") {
  TEST_CASE("the band is inclusive on both sides, for both order sides") {
    const RiskChecker checker{kLimits};
    for (const Side side : {Side::Buy, Side::Sell}) {
      CHECK(checker.check(order(side, 1, 5100), 5000) == RiskVerdict::Accept);
      CHECK(checker.check(order(side, 1, 4900), 5000) == RiskVerdict::Accept);
      CHECK(checker.check(order(side, 1, 5101), 5000) == RiskVerdict::OutsidePriceBand);
      CHECK(checker.check(order(side, 1, 4899), 5000) == RiskVerdict::OutsidePriceBand);
    }
  }

  TEST_CASE("every type with a price is checked, market orders are not") {
    const RiskChecker checker{kLimits};
    for (const OrderType type :
         {OrderType::Limit, OrderType::ImmediateOrCancel, OrderType::FillOrKill}) {
      CHECK(checker.check(order(Side::Buy, 1, 9000, type), 5000) == RiskVerdict::OutsidePriceBand);
    }
    CHECK(checker.check(order(Side::Buy, 1, 9000, OrderType::Market), 5000) == RiskVerdict::Accept);
  }

  TEST_CASE("no reference price skips the band") {
    const RiskChecker checker{kLimits};
    CHECK(checker.check(order(Side::Buy, 1, 9000), std::nullopt) == RiskVerdict::Accept);
  }

  TEST_CASE("extreme prices do not overflow the distance") {
    const RiskChecker checker{kLimits};
    constexpr Price kMin = std::numeric_limits<Price>::min();
    constexpr Price kMax = std::numeric_limits<Price>::max();
    CHECK(checker.check(order(Side::Buy, 1, kMin), 5000) == RiskVerdict::OutsidePriceBand);
    CHECK(checker.check(order(Side::Buy, 1, kMax), -5000) == RiskVerdict::OutsidePriceBand);
    CHECK(checker.check(order(Side::Buy, 1, kMin), kMax) == RiskVerdict::OutsidePriceBand);
    CHECK(checker.check(order(Side::Buy, 1, kMin), kMin) == RiskVerdict::Accept);
  }
}

TEST_SUITE("risk: rule order") {
  TEST_CASE("the first failing rule is reported") {
    RiskChecker checker{kLimits};
    checker.on_fill(kAlice, Side::Buy, 1500);
    // Breaks all three rules, then the last two, then only the band.
    CHECK(checker.check(order(Side::Buy, 1001, 9000), 5000) == RiskVerdict::OrderTooLarge);
    CHECK(checker.check(order(Side::Buy, 1, 9000), 5000) == RiskVerdict::PositionLimit);
    CHECK(checker.check(order(Side::Sell, 1, 9000), 5000) == RiskVerdict::OutsidePriceBand);
  }
}
