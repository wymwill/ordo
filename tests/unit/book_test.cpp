// OrderBook behavior as specified in order_book.hpp.

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <random>
#include <unordered_map>
#include <utility>
#include <vector>

#include "book/id_index.hpp"
#include "book/order_book.hpp"
#include "book/order_pool.hpp"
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

  TEST_CASE("prices far apart on one side keep best-first order") {
    // Spans larger than any initial window, stray far quotes and extreme int64 prices.
    OrderBook book;
    const std::vector<lob::Price> prices = {1000,  1001,      700,       5000,
                                            1,     -40,       999'999,   3'000'000,
                                            1'200, INT64_MAX, INT64_MIN, 1'000'000'000'000};
    lob::OrderId id = 1;
    for (const lob::Price p : prices) {
      REQUIRE(book.add(order(id++, Side::Buy, 1, p)));
      REQUIRE(book.add(order(id++, Side::Sell, 2, p)));
      REQUIRE(book.check_invariants());
    }
    std::vector<lob::Price> sorted = prices;
    std::sort(sorted.begin(), sorted.end());
    std::vector<lob::Price> asks;
    book.for_each_level(Side::Sell, [&](const LevelView& lv) {
      asks.push_back(lv.price);
      return true;
    });
    CHECK(asks == sorted);
    std::vector<lob::Price> bids;
    book.for_each_level(Side::Buy, [&](const LevelView& lv) {
      bids.push_back(lv.price);
      return true;
    });
    std::reverse(sorted.begin(), sorted.end());
    CHECK(bids == sorted);
    CHECK(book.best_price(Side::Buy) == INT64_MAX);
    CHECK(book.best_price(Side::Sell) == INT64_MIN);
    CHECK(book.level_qty(Side::Sell, 3'000'000) == 2);
    CHECK(book.level_qty(Side::Sell, 3'000'001) == 0);

    // Remove the best ask level one by one: the next best is always found.
    std::reverse(sorted.begin(), sorted.end());
    for (const lob::Price expected : sorted) {
      REQUIRE(book.best_price(Side::Sell) == expected);
      REQUIRE(book.remove(book.front(Side::Sell)->id));
      REQUIRE(book.check_invariants());
    }
    CHECK_FALSE(book.best_price(Side::Sell).has_value());
    CHECK(book.best_price(Side::Buy) == INT64_MAX);
  }

  TEST_CASE("a side that empties can move to a new price range") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Sell, 5, 100)));
    REQUIRE(book.remove(1));
    REQUIRE(book.add(order(2, Side::Sell, 7, 50'000'000)));
    REQUIRE(book.add(order(3, Side::Sell, 1, 50'000'002)));
    CHECK(book.best_price(Side::Sell) == 50'000'000);
    CHECK(book.front(Side::Sell)->id == 2);
    CHECK(book.check_invariants());
    REQUIRE(book.remove(2));
    CHECK(book.best_price(Side::Sell) == 50'000'002);
    CHECK(book.check_invariants());
  }

  TEST_CASE("a level keeps its queue when the price range grows around it") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 1, 500)));
    REQUIRE(book.add(order(2, Side::Buy, 2, 500)));
    REQUIRE(book.add(order(3, Side::Buy, 3, 100'000)));  // widens the range
    REQUIRE(book.add(order(4, Side::Buy, 4, 500)));
    REQUIRE(book.add(order(5, Side::Buy, 5, 2)));  // widens it the other way
    std::vector<lob::OrderId> ids;
    book.for_each_order(Side::Buy, 500, [&](const RestingOrder& o) { ids.push_back(o.id); });
    CHECK(ids == std::vector<lob::OrderId>{1, 2, 4});
    REQUIRE(book.reduce(2, 1));
    CHECK(book.find(2)->qty == 1);
    CHECK(book.level_qty(Side::Buy, 500) == 6);
    CHECK(book.front(Side::Buy)->id == 3);
    CHECK(book.check_invariants());
  }

  TEST_CASE("random adds and removes over a wide price range match a map model") {
    // Model: price -> total qty per side. Prices mix a dense cluster with rare far quotes, so
    // levels move between the window and the overflow as the range grows and empties.
    OrderBook book;
    std::map<lob::Price, std::uint64_t, std::greater<>> bid_model;
    std::map<lob::Price, std::uint64_t> ask_model;
    std::vector<RestingOrder> live;
    std::uint64_t state = 12345;
    const auto next = [&] {
      state = state * 6364136223846793005ULL + 1442695040888963407ULL;
      return state >> 33;
    };
    lob::OrderId next_id = 1;
    for (int step = 0; step < 20'000; ++step) {
      if (live.empty() || next() % 100 < 55) {
        const Side side = next() % 2 == 0 ? Side::Buy : Side::Sell;
        lob::Price price = 0;
        switch (next() % 10) {
          case 0:
            price = static_cast<lob::Price>(next() % 5'000'000);
            break;
          case 1:
            price = static_cast<lob::Price>(next() % 2'000'000'000);
            break;
          default:
            price = 10'000 + static_cast<lob::Price>(next() % 300);
        }
        const RestingOrder o =
            order(next_id++, side, 1 + static_cast<lob::Qty>(next() % 50), price);
        REQUIRE(book.add(o));
        live.push_back(o);
        if (side == Side::Buy) {
          bid_model[price] += o.qty;
        } else {
          ask_model[price] += o.qty;
        }
      } else {
        const std::size_t pick = next() % live.size();
        const RestingOrder o = live[pick];
        live[pick] = live.back();
        live.pop_back();
        REQUIRE(book.remove(o.id));
        auto erase = [&](auto& model) {
          if ((model[o.price] -= o.qty) == 0) model.erase(o.price);
        };
        if (o.side == Side::Buy) {
          erase(bid_model);
        } else {
          erase(ask_model);
        }
      }
      if (step % 97 == 0) REQUIRE(book.check_invariants());
      const auto compare = [&](Side side, const auto& model) {
        if (model.empty()) {
          CHECK_FALSE(book.best_price(side).has_value());
          return;
        }
        CHECK(book.best_price(side) == model.begin()->first);
        CHECK(book.front(side)->price == model.begin()->first);
      };
      compare(Side::Buy, bid_model);
      compare(Side::Sell, ask_model);
    }
    const auto all_levels = [&](Side side) {
      std::vector<std::pair<lob::Price, std::uint64_t>> out;
      book.for_each_level(side, [&](const LevelView& lv) {
        out.emplace_back(lv.price, lv.total_qty);
        return true;
      });
      return out;
    };
    CHECK(all_levels(Side::Buy) ==
          std::vector<std::pair<lob::Price, std::uint64_t>>(bid_model.begin(), bid_model.end()));
    CHECK(all_levels(Side::Sell) ==
          std::vector<std::pair<lob::Price, std::uint64_t>>(ask_model.begin(), ask_model.end()));
    CHECK(book.check_invariants());
  }
}

TEST_SUITE("book.queue") {
  TEST_CASE("removing the head, the tail and a middle order keeps the rest in arrival order") {
    OrderBook book;
    for (lob::OrderId id = 1; id <= 5; ++id) REQUIRE(book.add(order(id, Side::Sell, 10, 101)));
    REQUIRE(book.remove(1));  // head
    REQUIRE(book.remove(5));  // tail
    REQUIRE(book.remove(3));  // middle
    std::vector<lob::OrderId> ids;
    book.for_each_order(Side::Sell, 101, [&](const RestingOrder& o) { ids.push_back(o.id); });
    CHECK(ids == std::vector<lob::OrderId>{2, 4});
    REQUIRE(book.add(order(6, Side::Sell, 10, 101)));
    ids.clear();
    book.for_each_order(Side::Sell, 101, [&](const RestingOrder& o) { ids.push_back(o.id); });
    CHECK(ids == std::vector<lob::OrderId>{2, 4, 6});
    CHECK(book.front(Side::Sell)->id == 2);
    CHECK(book.check_invariants());
  }

  TEST_CASE("a level emptied and refilled starts a fresh queue") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 10, 99)));
    REQUIRE(book.remove(1));
    REQUIRE(book.add(order(2, Side::Buy, 7, 99)));
    REQUIRE(book.add(order(3, Side::Buy, 8, 99)));
    CHECK(book.front(Side::Buy)->id == 2);
    CHECK(book.level_qty(Side::Buy, 99) == 15);
    CHECK(book.check_invariants());
  }

  TEST_CASE("orders stay intact when the book grows past its initial capacity") {
    OrderBook book{2};
    for (lob::OrderId id = 1; id <= 100; ++id) {
      REQUIRE(book.add(order(id, Side::Buy, static_cast<lob::Qty>(id), 100 - (id % 5))));
    }
    for (lob::OrderId id = 1; id <= 100; ++id) {
      const RestingOrder* o = book.find(id);
      REQUIRE(o != nullptr);
      CHECK(o->qty == id);
    }
    CHECK(book.order_count() == 100);
    CHECK(book.check_invariants());
  }

  TEST_CASE("a moved book keeps its orders and stays usable") {
    OrderBook book;
    REQUIRE(book.add(order(1, Side::Buy, 10, 99)));
    OrderBook moved = std::move(book);
    CHECK(moved.find(1) != nullptr);
    REQUIRE(moved.add(order(2, Side::Buy, 5, 99)));
    CHECK(moved.level_qty(Side::Buy, 99) == 15);
    CHECK(moved.check_invariants());
  }
}

TEST_SUITE("book.pool") {
  using Pool = lob::book::SlotPool<int>;

  TEST_CASE("allocate hands out distinct slots holding the value, links cleared") {
    Pool pool{4};
    const auto a = pool.allocate(1);
    const auto b = pool.allocate(2);
    CHECK(a != b);
    CHECK(pool[a].value == 1);
    CHECK(pool[b].value == 2);
    CHECK(pool[a].prev == Pool::kNull);
    CHECK(pool[a].next == Pool::kNull);
    CHECK(pool.size() == 2);
  }

  TEST_CASE("released slots are reused most recent first, before new ones") {
    Pool pool{8};
    const auto a = pool.allocate(1);
    const auto b = pool.allocate(2);
    pool.release(a);
    pool.release(b);
    CHECK(pool.size() == 0);
    CHECK(pool.allocate(3) == b);
    CHECK(pool.allocate(4) == a);
    CHECK(pool[a].next == Pool::kNull);  // free-list link does not leak out
  }

  TEST_CASE("the pool doubles when full and keeps indices and values") {
    Pool pool{2};
    std::vector<Pool::Index> slots;
    for (int i = 0; i < 9; ++i) slots.push_back(pool.allocate(i));
    CHECK(pool.capacity() == 16);
    for (int i = 0; i < 9; ++i) CHECK(pool[slots[static_cast<std::size_t>(i)]].value == i);
  }

  TEST_CASE("steady churn never grows the pool past its peak") {
    Pool pool{4};
    std::vector<Pool::Index> live;
    for (int round = 0; round < 1000; ++round) {
      for (int i = 0; i < 4; ++i) live.push_back(pool.allocate(round));
      for (const auto index : live) pool.release(index);
      live.clear();
    }
    CHECK(pool.capacity() == 4);
  }

  TEST_CASE("a zero capacity request still gives a usable pool") {
    Pool pool{0};
    CHECK(pool.capacity() == 1);
    const auto a = pool.allocate(7);
    const auto b = pool.allocate(8);
    CHECK(pool[a].value == 7);
    CHECK(pool[b].value == 8);
  }
}

TEST_SUITE("book: id index") {
  using lob::book::IdIndex;

  TEST_CASE("insert, find and erase") {
    IdIndex index;
    CHECK(index.empty());
    CHECK(index.find(7) == IdIndex::kNoSlot);
    CHECK(index.insert(7, 70));
    CHECK(index.insert(0, 1));  // every id is a valid key, including 0 and the maximum
    CHECK(index.insert(UINT64_MAX, 2));
    CHECK(index.size() == 3);
    CHECK(index.find(7) == 70);
    CHECK(index.find(0) == 1);
    CHECK(index.find(UINT64_MAX) == 2);
    CHECK(index.find(8) == IdIndex::kNoSlot);

    CHECK(index.erase(7));
    CHECK_FALSE(index.erase(7));
    CHECK(index.find(7) == IdIndex::kNoSlot);
    CHECK(index.find(0) == 1);
    CHECK(index.size() == 2);
  }

  TEST_CASE("a duplicate insert is refused and keeps the first value") {
    IdIndex index;
    CHECK(index.insert(5, 50));
    CHECK_FALSE(index.insert(5, 51));
    CHECK(index.find(5) == 50);
    CHECK(index.size() == 1);
  }

  TEST_CASE("grows past its initial size and keeps every entry") {
    IdIndex index{4};
    const std::size_t initial = index.bucket_count();
    for (std::uint32_t i = 0; i < 10'000; ++i) REQUIRE(index.insert(i * 1'000'003ULL, i));
    CHECK(index.bucket_count() > initial);
    CHECK(index.bucket_count() >= 2 * index.size());
    for (std::uint32_t i = 0; i < 10'000; ++i) REQUIRE(index.find(i * 1'000'003ULL) == i);
  }

  TEST_CASE("does not grow under churn at a steady size") {
    IdIndex index{1000};
    const std::size_t buckets = index.bucket_count();
    for (std::uint64_t id = 0; id < 200'000; ++id) {
      REQUIRE(index.insert(id, static_cast<std::uint32_t>(id)));
      if (id >= 1000) REQUIRE(index.erase(id - 1000));
    }
    CHECK(index.size() == 1000);
    CHECK(index.bucket_count() == buckets);
    for (std::uint64_t id = 199'000; id < 200'000; ++id) CHECK(index.find(id) == id);
  }

  TEST_CASE("matches std::unordered_map under random insert and erase") {
    // Small key range so probe runs collide, wrap around the table and get erased from the
    // middle, which exercises backward-shift deletion.
    IdIndex index;
    std::unordered_map<lob::OrderId, std::uint32_t> model;
    std::mt19937_64 rng{42};
    for (std::uint32_t step = 0; step < 200'000; ++step) {
      const lob::OrderId id = rng() % 512;
      if (rng() % 2 == 0) {
        const bool inserted = model.try_emplace(id, step).second;
        REQUIRE(index.insert(id, step) == inserted);
      } else {
        REQUIRE(index.erase(id) == (model.erase(id) == 1));
      }
      REQUIRE(index.size() == model.size());
      if (step % 1000 == 0) {
        for (lob::OrderId k = 0; k < 512; ++k) {
          const auto it = model.find(k);
          REQUIRE(index.find(k) == (it == model.end() ? IdIndex::kNoSlot : it->second));
        }
      }
    }
  }
}
