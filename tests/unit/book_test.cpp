// OrderBook behavior as specified in order_book.hpp.

#include <doctest/doctest.h>

#include <array>
#include <vector>

#include "book/order_book.hpp"
#include "printing.hpp"

using lob::Side;
using lob::book::LevelView;
using lob::book::OrderBook;
using lob::book::RestingOrder;

namespace {

RestingOrder order(lob::OrderId id, Side side, lob::Qty qty, lob::Price price) {
  return {.id = id, .client = 1, .side = side, .price = price, .qty = qty};
}

}  // namespace

TEST_SUITE("book") {
  TEST_CASE("a new book is empty on both sides") {
    const OrderBook book;
    CHECK(book.empty());
    CHECK(book.order_count() == 0);
    for (const Side side : {Side::Buy, Side::Sell}) {
      CHECK_FALSE(book.best_price(side).has_value());
      CHECK(book.front(side) == nullptr);
      std::array<LevelView, 10> levels{};
      CHECK(book.depth(side, levels) == 0);
    }
    CHECK(book.find(42) == nullptr);
    CHECK(book.check_invariants());
  }

  TEST_CASE("add stores the order exactly as given") {
    OrderBook book;
    const RestingOrder o = order(7, Side::Buy, 10, 100);
    REQUIRE(book.add(o));
    REQUIRE(book.find(7) != nullptr);
    CHECK(*book.find(7) == o);
    CHECK(book.order_count() == 1);
    CHECK_FALSE(book.empty());
    CHECK(book.check_invariants());
  }

  TEST_CASE("add rejects zero qty and duplicate ids without changing anything") {
    OrderBook book;
    CHECK_FALSE(book.add(order(1, Side::Buy, 0, 100)));
    CHECK(book.empty());
    REQUIRE(book.add(order(1, Side::Buy, 10, 100)));
    CHECK_FALSE(book.add(order(1, Side::Sell, 5, 200)));  // same id, other side
    CHECK(book.order_count() == 1);
    CHECK(book.find(1)->side == Side::Buy);
    CHECK_FALSE(book.best_price(Side::Sell).has_value());
  }

  TEST_CASE("best bid is the highest, best ask is the lowest") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 1, 99)));
    REQUIRE(book.add(order(2, Side::Buy, 1, 101)));
    REQUIRE(book.add(order(3, Side::Buy, 1, 100)));
    REQUIRE(book.add(order(4, Side::Sell, 1, 105)));
    REQUIRE(book.add(order(5, Side::Sell, 1, 103)));
    REQUIRE(book.add(order(6, Side::Sell, 1, 104)));
    CHECK(book.best_price(Side::Buy) == 101);
    CHECK(book.best_price(Side::Sell) == 103);
    CHECK(book.front(Side::Buy)->id == 2);
    CHECK(book.front(Side::Sell)->id == 5);
  }

  TEST_CASE("the book stores crossed orders if told to (matching is not its job)") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 1, 105)));
    REQUIRE(book.add(order(2, Side::Sell, 1, 100)));
    CHECK(book.best_price(Side::Buy) == 105);
    CHECK(book.best_price(Side::Sell) == 100);
  }

  TEST_CASE("front is the oldest order at the best price (FIFO)") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Sell, 5, 100)));
    REQUIRE(book.add(order(2, Side::Sell, 5, 100)));
    REQUIRE(book.add(order(3, Side::Sell, 5, 100)));
    CHECK(book.front(Side::Sell)->id == 1);
    REQUIRE(book.remove(1));
    CHECK(book.front(Side::Sell)->id == 2);
    REQUIRE(book.add(order(1, Side::Sell, 5, 100)));  // re-added: goes to the back
    REQUIRE(book.remove(2));
    CHECK(book.front(Side::Sell)->id == 3);
    REQUIRE(book.remove(3));
    CHECK(book.front(Side::Sell)->id == 1);
  }

  TEST_CASE("depth aggregates each level, best first, and respects the buffer size") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 10, 100)));
    REQUIRE(book.add(order(2, Side::Buy, 5, 100)));
    REQUIRE(book.add(order(3, Side::Buy, 7, 98)));
    REQUIRE(book.add(order(4, Side::Buy, 1, 99)));

    std::array<LevelView, 5> levels{};
    REQUIRE(book.depth(Side::Buy, levels) == 3);
    CHECK(levels[0] == LevelView{.price = 100, .total_qty = 15, .order_count = 2});
    CHECK(levels[1] == LevelView{.price = 99, .total_qty = 1, .order_count = 1});
    CHECK(levels[2] == LevelView{.price = 98, .total_qty = 7, .order_count = 1});

    std::array<LevelView, 2> two{};
    REQUIRE(book.depth(Side::Buy, two) == 2);
    CHECK(two[1].price == 99);

    CHECK(book.depth(Side::Buy, std::span<LevelView>{}) == 0);
    CHECK(book.depth(Side::Sell, levels) == 0);
  }

  TEST_CASE("level totals use 64 bits") {
    OrderBook book;
    const lob::Qty big = 4'000'000'000U;
    REQUIRE(book.add(order(1, Side::Sell, big, 100)));
    REQUIRE(book.add(order(2, Side::Sell, big, 100)));
    std::array<LevelView, 1> level{};
    REQUIRE(book.depth(Side::Sell, level) == 1);
    CHECK(level[0].total_qty == 8'000'000'000ULL);
  }

  TEST_CASE("remove takes an order out of the middle of a queue") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 1, 100)));
    REQUIRE(book.add(order(2, Side::Buy, 2, 100)));
    REQUIRE(book.add(order(3, Side::Buy, 3, 100)));
    REQUIRE(book.remove(2));
    CHECK(book.find(2) == nullptr);
    CHECK(book.order_count() == 2);
    std::array<LevelView, 1> level{};
    REQUIRE(book.depth(Side::Buy, level) == 1);
    CHECK(level[0] == LevelView{.price = 100, .total_qty = 4, .order_count = 2});
    CHECK(book.check_invariants());
  }

  TEST_CASE("removing the last order of a level removes the level") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Sell, 1, 100)));
    REQUIRE(book.add(order(2, Side::Sell, 1, 101)));
    REQUIRE(book.remove(1));
    CHECK(book.best_price(Side::Sell) == 101);
    std::array<LevelView, 5> levels{};
    CHECK(book.depth(Side::Sell, levels) == 1);
    REQUIRE(book.remove(2));
    CHECK(book.empty());
    CHECK_FALSE(book.best_price(Side::Sell).has_value());
  }

  TEST_CASE("remove of an unknown id fails") {
    OrderBook book;
    CHECK_FALSE(book.remove(1));
    REQUIRE(book.add(order(1, Side::Buy, 1, 100)));
    REQUIRE(book.remove(1));
    CHECK_FALSE(book.remove(1));
  }

  TEST_CASE("reduce keeps queue position") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 10, 100)));
    REQUIRE(book.add(order(2, Side::Buy, 10, 100)));
    REQUIRE(book.reduce(1, 7));
    CHECK(book.find(1)->qty == 3);
    CHECK(book.front(Side::Buy)->id == 1);
    std::array<LevelView, 1> level{};
    REQUIRE(book.depth(Side::Buy, level) == 1);
    CHECK(level[0].total_qty == 13);
    CHECK(book.check_invariants());
  }

  TEST_CASE("reduce to zero removes the order") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 10, 100)));
    REQUIRE(book.reduce(1, 10));
    CHECK(book.find(1) == nullptr);
    CHECK(book.empty());
  }

  TEST_CASE("reduce rejects unknown ids, zero and too much") {
    OrderBook book;
    CHECK_FALSE(book.reduce(1, 1));
    REQUIRE(book.add(order(1, Side::Buy, 10, 100)));
    CHECK_FALSE(book.reduce(1, 0));
    CHECK_FALSE(book.reduce(1, 11));
    CHECK(book.find(1)->qty == 10);
  }

  TEST_CASE("level_qty reports one level by price, 0 if absent") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 10, 100)));
    REQUIRE(book.add(order(2, Side::Buy, 5, 100)));
    REQUIRE(book.add(order(3, Side::Buy, 7, 98)));
    CHECK(book.level_qty(Side::Buy, 100) == 15);
    CHECK(book.level_qty(Side::Buy, 98) == 7);
    CHECK(book.level_qty(Side::Buy, 99) == 0);
    CHECK(book.level_qty(Side::Sell, 100) == 0);
  }

  TEST_CASE("for_each_order lists one level oldest first") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 1, 100)));
    REQUIRE(book.add(order(2, Side::Buy, 2, 99)));
    REQUIRE(book.add(order(3, Side::Buy, 3, 100)));
    std::vector<lob::OrderId> ids;
    book.for_each_order(Side::Buy, 100, [&](const RestingOrder& o) { ids.push_back(o.id); });
    CHECK(ids == std::vector<lob::OrderId>{1, 3});
    ids.clear();
    book.for_each_order(Side::Sell, 100, [&](const RestingOrder& o) { ids.push_back(o.id); });
    CHECK(ids.empty());
  }

  TEST_CASE("for_each_level walks best first and stops when told") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Sell, 1, 103)));
    REQUIRE(book.add(order(2, Side::Sell, 2, 101)));
    REQUIRE(book.add(order(3, Side::Sell, 3, 102)));
    std::vector<lob::Price> seen;
    book.for_each_level(Side::Sell, [&](const LevelView& lv) {
      seen.push_back(lv.price);
      return seen.size() < 2;
    });
    CHECK(seen == std::vector<lob::Price>{101, 102});
  }
}
