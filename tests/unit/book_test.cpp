#include <doctest/doctest.h>

#include <array>

#include "book/order_book.hpp"

using lob::Side;
using lob::book::LevelView;
using lob::book::OrderBook;

// M1 adds the real behaviour tests. These only pin down the empty book.
TEST_CASE("book: a new book is empty on both sides") {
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
}
