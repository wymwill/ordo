// Heap allocations on the book and engine hot path, counted by replacing global operator new in
// this binary only.

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <vector>

#include "book/order_book.hpp"
#include "matching/matching_engine.hpp"
#include "order_flow.hpp"

namespace {
std::uint64_t g_allocations = 0;

void* counted_alloc(std::size_t size) {
  ++g_allocations;
  if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
  throw std::bad_alloc();
}
void* counted_alloc(std::size_t size, std::align_val_t align) {
  ++g_allocations;
  const auto a = static_cast<std::size_t>(align);
  if (void* p = std::aligned_alloc(a, (size + a - 1) / a * a)) return p;
  throw std::bad_alloc();
}
}  // namespace

void* operator new(std::size_t size) { return counted_alloc(size); }
void* operator new[](std::size_t size) { return counted_alloc(size); }
void* operator new(std::size_t size, std::align_val_t a) { return counted_alloc(size, a); }
void* operator new[](std::size_t size, std::align_val_t a) { return counted_alloc(size, a); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

using namespace lob;

namespace {

class NullSink final : public matching::EventSink {
 public:
  void on_event(const matching::Event&) override { ++events; }
  std::uint64_t events = 0;
};

/// Non-virtual sink for BasicMatchingEngine.
struct DirectNullSink {
  template <class E>
  void on_event(const E&) {
    ++events;
  }
  std::uint64_t events = 0;
};

/// Adds `n` orders over 20 prices per side, reduces some, then removes them all.
void churn(book::OrderBook& book, OrderId first_id, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i) {
    const Side side = i % 2 == 0 ? Side::Buy : Side::Sell;
    const Price price =
        side == Side::Buy ? 990 - static_cast<Price>(i % 20) : 1010 + static_cast<Price>(i % 20);
    const OrderId id = first_id + i;
    REQUIRE(book.add({.id = id, .client = 1, .side = side, .price = price, .qty = 10}));
  }
  for (std::size_t i = 0; i < n; i += 3) REQUIRE(book.reduce(first_id + i, 4));
  for (std::size_t i = 0; i < n; ++i) REQUIRE(book.remove(first_id + i));
}

}  // namespace

TEST_SUITE("allocations") {
  TEST_CASE("the book does not allocate once it has held its peak number of orders") {
    book::OrderBook book;
    churn(book, 1, 3000);  // warm-up: pool, index nodes and both ladders reach their size
    const std::uint64_t before = g_allocations;
    for (OrderId round = 1; round <= 5; ++round) churn(book, round * 10'000, 3000);
    CHECK(g_allocations - before == 0);
    CHECK(book.empty());
    CHECK(book.check_invariants());
  }

  TEST_CASE("the book grows past its preallocated capacity") {
    book::OrderBook book{16};
    churn(book, 1, 1000);
    CHECK(book.empty());
    CHECK(book.check_invariants());
  }

  TEST_CASE("the engine does not allocate per command after warm-up on the synthetic flow") {
    constexpr std::size_t kWarmup = 5'000;
    constexpr std::size_t kMeasured = 15'000;
    std::vector<matching::Command> commands;
    commands.reserve(kWarmup + kMeasured);
    {
      matching::RecordingSink recording;
      matching::MatchingEngine engine{recording};
      testing::Ledger ledger;
      testing::OrderFlow flow{1};
      for (std::size_t i = 0; i < kWarmup + kMeasured; ++i) {
        const matching::Command command = flow.next(ledger);
        recording.events.clear();
        engine.apply(command);
        REQUIRE(ledger.check(command, recording.events, engine.book()).empty());
        commands.push_back(command);
      }
    }

    const auto check_engine = [&]<class Sink, class Engine>(Sink& sink, Engine& engine) {
      for (std::size_t i = 0; i < kWarmup; ++i) engine.apply(commands[i]);
      const std::uint64_t before = g_allocations;
      for (std::size_t i = kWarmup; i < commands.size(); ++i) engine.apply(commands[i]);
      CHECK(g_allocations - before == 0);
      CHECK(sink.events > kMeasured);
    };
    SUBCASE("virtual sink") {
      NullSink sink;
      matching::MatchingEngine engine{sink};
      check_engine(sink, engine);
    }
    SUBCASE("direct sink") {
      DirectNullSink sink;
      matching::BasicMatchingEngine<DirectNullSink> engine{sink};
      check_engine(sink, engine);
    }
  }
}
