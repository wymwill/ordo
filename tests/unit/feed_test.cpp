#include <doctest/doctest.h>

#include <array>
#include <variant>

#include "book/order_book.hpp"
#include "feed/feed_event.hpp"
#include "feed/itch.hpp"
#include "feed/lobster.hpp"

using namespace lob;
using namespace lob::feed;

TEST_CASE("feed: FeedEvent holds each kind of book change") {
  FeedEvent event = FeedAdd{.id = 1, .side = Side::Buy, .price = 100, .qty = 5};
  CHECK(std::holds_alternative<FeedAdd>(event));
  event = FeedDelete{.id = 1};
  CHECK(std::holds_alternative<FeedDelete>(event));
}

// ---- parse_lobster_line ---------------------------------------------------------------------
// Lines follow the LOBSTER message format: Time,Type,OrderID,Size,Price,Direction.
// TODO: add a few lines copied verbatim from a real sample file.

TEST_SUITE("feed: parse_lobster_line") {
  TEST_CASE("type 1 submit is an add, price stays in integer ticks") {
    FeedEvent out;
    REQUIRE(parse_lobster_line("34200.01746,1,16113575,18,5853300,1", out) == ParseStatus::Ok);
    const auto* add = std::get_if<FeedAdd>(&out);
    REQUIRE(add != nullptr);
    CHECK(add->id == 16113575);
    CHECK(add->side == Side::Buy);
    CHECK(add->price == 5853300);  // $585.33 x 10000
    CHECK(add->qty == 18);
  }

  TEST_CASE("direction -1 is a sell") {
    FeedEvent out;
    REQUIRE(parse_lobster_line("34200.18961,1,16120456,50,5859400,-1", out) == ParseStatus::Ok);
    const auto* add = std::get_if<FeedAdd>(&out);
    REQUIRE(add != nullptr);
    CHECK(add->side == Side::Sell);
  }

  TEST_CASE("type 2 partial cancel is a reduce that is not an execution") {
    FeedEvent out;
    REQUIRE(parse_lobster_line("34201.10023,2,16113575,8,5853300,1", out) == ParseStatus::Ok);
    const auto* red = std::get_if<FeedReduce>(&out);
    REQUIRE(red != nullptr);
    CHECK(red->id == 16113575);
    CHECK(red->qty == 8);
    CHECK_FALSE(red->is_execution);
  }

  TEST_CASE("type 3 full delete") {
    FeedEvent out;
    REQUIRE(parse_lobster_line("34202.50001,3,16113575,10,5853300,1", out) == ParseStatus::Ok);
    const auto* del = std::get_if<FeedDelete>(&out);
    REQUIRE(del != nullptr);
    CHECK(del->id == 16113575);
  }

  TEST_CASE("type 4 visible execution is a reduce that is an execution") {
    FeedEvent out;
    REQUIRE(parse_lobster_line("34203.00012,4,16120456,20,5859400,-1", out) == ParseStatus::Ok);
    const auto* red = std::get_if<FeedReduce>(&out);
    REQUIRE(red != nullptr);
    CHECK(red->id == 16120456);
    CHECK(red->qty == 20);
    CHECK(red->is_execution);
  }

  TEST_CASE("types 5, 6 and 7 do not change the visible book") {
    FeedEvent out;
    CHECK(parse_lobster_line("34204.10000,5,0,100,5857000,-1", out) == ParseStatus::Ignored);
    CHECK(parse_lobster_line("34205.10000,6,0,100,5857000,1", out) == ParseStatus::Ignored);
    CHECK(parse_lobster_line("34206.10000,7,0,0,-1,-1", out) == ParseStatus::Ignored);
  }

  TEST_CASE("large ids and prices do not overflow") {
    FeedEvent out;
    REQUIRE(parse_lobster_line("57599.99999,1,4294967296,1,99999999,1", out) == ParseStatus::Ok);
    const auto* add = std::get_if<FeedAdd>(&out);
    REQUIRE(add != nullptr);
    CHECK(add->id == 4294967296ULL);
    CHECK(add->price == 99999999);
  }

  TEST_CASE("broken lines are malformed") {
    FeedEvent out;
    CHECK(parse_lobster_line("", out) == ParseStatus::Malformed);
    CHECK(parse_lobster_line("34200.01746,1,16113575,18,5853300", out) ==
          ParseStatus::Malformed);  // 5 fields
    CHECK(parse_lobster_line("34200.01746,1,16113575,18,5853300,1,9", out) ==
          ParseStatus::Malformed);  // 7 fields
    CHECK(parse_lobster_line("34200.01746,9,16113575,18,5853300,1", out) ==
          ParseStatus::Malformed);  // unknown type
    CHECK(parse_lobster_line("34200.01746,1,abc,18,5853300,1", out) ==
          ParseStatus::Malformed);  // non-numeric id
    CHECK(parse_lobster_line("34200.01746,1,16113575,18,5853300,0", out) ==
          ParseStatus::Malformed);  // direction must be 1 or -1
    CHECK(parse_lobster_line("34200.01746,1,16113575,18,5853300.5,1", out) ==
          ParseStatus::Malformed);  // price is an integer, never a decimal
    CHECK(parse_lobster_line("34200.01746,1,16113575,-18,5853300,1", out) ==
          ParseStatus::Malformed);  // negative size
  }

  TEST_CASE("a trailing carriage return (Windows line ending) is tolerated") {
    FeedEvent out;
    CHECK(parse_lobster_line("34200.01746,1,16113575,18,5853300,1\r", out) == ParseStatus::Ok);
  }
}

// ---- apply -----------------------------------------------------------------------------------
// These also exercise OrderBook.

namespace {
constexpr OrderId kA = 1;
constexpr OrderId kB = 2;

std::size_t bid_levels(const book::OrderBook& b, std::array<book::LevelView, 4>& out) {
  return b.depth(Side::Buy, out);
}
}  // namespace

TEST_SUITE("feed: apply") {
  TEST_CASE("add rests the order") {
    book::OrderBook b;
    REQUIRE(apply(FeedAdd{.id = kA, .side = Side::Buy, .price = 100, .qty = 5}, b));
    const auto* o = b.find(kA);
    REQUIRE(o != nullptr);
    CHECK(o->qty == 5);
    CHECK(b.best_price(Side::Buy) == 100);
  }

  TEST_CASE("duplicate add is rejected and changes nothing") {
    book::OrderBook b;
    REQUIRE(apply(FeedAdd{.id = kA, .side = Side::Buy, .price = 100, .qty = 5}, b));
    CHECK_FALSE(apply(FeedAdd{.id = kA, .side = Side::Sell, .price = 101, .qty = 7}, b));
    CHECK(b.order_count() == 1);
    CHECK(b.find(kA)->qty == 5);
  }

  TEST_CASE("partial reduce keeps queue position") {
    book::OrderBook b;
    REQUIRE(apply(FeedAdd{.id = kA, .side = Side::Buy, .price = 100, .qty = 5}, b));
    REQUIRE(apply(FeedAdd{.id = kB, .side = Side::Buy, .price = 100, .qty = 5}, b));
    REQUIRE(apply(FeedReduce{.id = kA, .qty = 3, .is_execution = false}, b));
    CHECK(b.find(kA)->qty == 2);
    CHECK(b.front(Side::Buy)->id == kA);
    std::array<book::LevelView, 4> lv{};
    REQUIRE(bid_levels(b, lv) == 1);
    CHECK(lv[0].total_qty == 7);
  }

  TEST_CASE("an execution of the full remaining qty removes the order") {
    book::OrderBook b;
    REQUIRE(apply(FeedAdd{.id = kA, .side = Side::Sell, .price = 101, .qty = 5}, b));
    REQUIRE(apply(FeedReduce{.id = kA, .qty = 5, .is_execution = true}, b));
    CHECK(b.find(kA) == nullptr);
    CHECK_FALSE(b.best_price(Side::Sell).has_value());
  }

  TEST_CASE("reduce larger than the remaining qty is rejected and changes nothing") {
    book::OrderBook b;
    REQUIRE(apply(FeedAdd{.id = kA, .side = Side::Buy, .price = 100, .qty = 5}, b));
    CHECK_FALSE(apply(FeedReduce{.id = kA, .qty = 6, .is_execution = true}, b));
    CHECK(b.find(kA)->qty == 5);
  }

  TEST_CASE("delete removes the order and its empty level") {
    book::OrderBook b;
    REQUIRE(apply(FeedAdd{.id = kA, .side = Side::Buy, .price = 100, .qty = 5}, b));
    REQUIRE(apply(FeedDelete{.id = kA}, b));
    CHECK(b.empty());
    CHECK_FALSE(b.best_price(Side::Buy).has_value());
  }

  TEST_CASE("unknown ids are rejected, never guessed") {
    book::OrderBook b;
    CHECK_FALSE(apply(FeedDelete{.id = 42}, b));
    CHECK_FALSE(apply(FeedReduce{.id = 42, .qty = 1, .is_execution = false}, b));
    CHECK_FALSE(apply(FeedReplace{.old_id = 42, .new_id = 43, .price = 100, .qty = 1}, b));
    CHECK(b.empty());
  }

  TEST_CASE("replace loses priority: the new order goes to the back") {
    book::OrderBook b;
    REQUIRE(apply(FeedAdd{.id = kA, .side = Side::Buy, .price = 100, .qty = 5}, b));
    REQUIRE(apply(FeedAdd{.id = kB, .side = Side::Buy, .price = 100, .qty = 5}, b));
    REQUIRE(apply(FeedReplace{.old_id = kA, .new_id = 3, .price = 100, .qty = 5}, b));
    CHECK(b.find(kA) == nullptr);
    REQUIRE(b.find(3) != nullptr);
    CHECK(b.find(3)->side == Side::Buy);  // keeps the old order's side
    CHECK(b.front(Side::Buy)->id == kB);
  }

  TEST_CASE("replace onto an id already in the book is rejected and changes nothing") {
    book::OrderBook b;
    REQUIRE(apply(FeedAdd{.id = kA, .side = Side::Buy, .price = 100, .qty = 5}, b));
    REQUIRE(apply(FeedAdd{.id = kB, .side = Side::Buy, .price = 99, .qty = 5}, b));
    CHECK_FALSE(apply(FeedReplace{.old_id = kA, .new_id = kB, .price = 98, .qty = 1}, b));
    CHECK(b.find(kA)->qty == 5);
    CHECK(b.find(kB)->price == 99);
  }
}
