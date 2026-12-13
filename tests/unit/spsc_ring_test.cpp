#include <doctest/doctest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <thread>

#include "core/spsc_ring.hpp"

using lob::SpscRing;

TEST_CASE("spsc ring: capacity must be a power of two") {
  CHECK_THROWS_AS(SpscRing<int>(0), std::invalid_argument);
  CHECK_THROWS_AS(SpscRing<int>(3), std::invalid_argument);
  CHECK_THROWS_AS(SpscRing<int>(1000), std::invalid_argument);
  CHECK(SpscRing<int>(1).capacity() == 1);
  CHECK(SpscRing<int>(1024).capacity() == 1024);
}

TEST_CASE("spsc ring: head, tail and shared state are on separate cache lines") {
  static_assert(alignof(SpscRing<int>) >= lob::kFalseSharingRange);
  static_assert(sizeof(SpscRing<int>) >= 3 * lob::kFalseSharingRange);
}

TEST_CASE("spsc ring: empty queue") {
  SpscRing<int> ring(4);
  int out = -1;
  CHECK(ring.front() == nullptr);
  CHECK_FALSE(ring.try_pop(out));
  CHECK(out == -1);
  CHECK(ring.empty_approx());
  CHECK(ring.size_approx() == 0);
}

TEST_CASE("spsc ring: fills to capacity, rejects when full, drains in FIFO order") {
  SpscRing<int> ring(4);
  for (int i = 0; i < 4; ++i) REQUIRE(ring.try_push(i));
  CHECK(ring.size_approx() == 4);
  CHECK_FALSE(ring.try_push(99));
  CHECK(ring.size_approx() == 4);

  int out = -1;
  for (int i = 0; i < 4; ++i) {
    REQUIRE(ring.try_pop(out));
    CHECK(out == i);
  }
  CHECK_FALSE(ring.try_pop(out));
  CHECK(ring.empty_approx());
}

TEST_CASE("spsc ring: a freed slot is reusable at once") {
  SpscRing<int> ring(2);
  REQUIRE(ring.try_push(1));
  REQUIRE(ring.try_push(2));
  CHECK_FALSE(ring.try_push(3));
  int out = 0;
  REQUIRE(ring.try_pop(out));
  CHECK(out == 1);
  CHECK(ring.try_push(3));
  CHECK_FALSE(ring.try_push(4));
  REQUIRE(ring.try_pop(out));
  CHECK(out == 2);
  REQUIRE(ring.try_pop(out));
  CHECK(out == 3);
}

TEST_CASE("spsc ring: capacity 1") {
  SpscRing<int> ring(1);
  int out = 0;
  for (int i = 0; i < 10; ++i) {
    REQUIRE(ring.try_push(i));
    CHECK_FALSE(ring.try_push(-1));
    REQUIRE(ring.try_pop(out));
    CHECK(out == i);
    CHECK_FALSE(ring.try_pop(out));
  }
}

TEST_CASE("spsc ring: order survives many wrap-arounds at every fill level") {
  SpscRing<std::uint64_t> ring(8);
  std::uint64_t next_in = 0;
  std::uint64_t next_out = 0;
  for (int round = 0; round < 1000; ++round) {
    const int pushes = 1 + round % 8;
    for (int i = 0; i < pushes && ring.try_push(next_in); ++i) ++next_in;
    const int pops = 1 + (round * 7) % 8;
    std::uint64_t out = 0;
    for (int i = 0; i < pops && ring.try_pop(out); ++i) {
      REQUIRE(out == next_out);
      ++next_out;
    }
    REQUIRE(ring.size_approx() == next_in - next_out);
  }
  CHECK(next_in > 8 * 100);
}

TEST_CASE("spsc ring: front and pop read in place") {
  SpscRing<int> ring(4);
  REQUIRE(ring.try_push(7));
  REQUIRE(ring.try_push(8));
  int* first = ring.front();
  REQUIRE(first != nullptr);
  CHECK(*first == 7);
  CHECK(ring.front() == first);  // front does not consume
  *first = 70;                   // the consumer owns the slot until pop
  CHECK(*ring.front() == 70);
  ring.pop();
  REQUIRE(ring.front() != nullptr);
  CHECK(*ring.front() == 8);
  ring.pop();
  CHECK(ring.front() == nullptr);
}

TEST_CASE("spsc ring: move-only elements") {
  SpscRing<std::unique_ptr<int>> ring(2);
  auto value = std::make_unique<int>(5);
  REQUIRE(ring.try_push(std::move(value)));
  CHECK(value == nullptr);

  REQUIRE(ring.try_push(std::make_unique<int>(6)));
  auto rejected = std::make_unique<int>(7);
  CHECK_FALSE(ring.try_push(std::move(rejected)));
  REQUIRE(rejected != nullptr);  // left untouched when full
  CHECK(*rejected == 7);

  std::unique_ptr<int> out;
  REQUIRE(ring.try_pop(out));
  CHECK(*out == 5);
  REQUIRE(ring.try_pop(out));
  CHECK(*out == 6);
}

namespace {

// Several plain (non-atomic) fields: the consumer sees a consistent element only if the release
// store of the tail orders all of the producer's writes before it.
struct Message {
  std::uint64_t seq = 0;
  std::uint64_t twice = 0;
  std::uint64_t inverted = 0;
};

// Producer sends 0..count-1; the consumer checks that each arrives exactly once, in order and
// whole. Returns the number of bad messages.
std::uint64_t run_two_threads(std::size_t capacity, std::uint64_t count) {
  SpscRing<Message> ring(capacity);
  std::thread producer([&] {
    for (std::uint64_t i = 0; i < count; ++i) {
      const Message m{i, 2 * i, ~i};
      while (!ring.try_push(m)) {
      }
    }
  });

  std::uint64_t bad = 0;
  std::uint64_t expected = 0;
  while (expected < count) {
    // Alternate both consumer paths.
    if (expected % 2 == 0) {
      Message m;
      if (!ring.try_pop(m)) continue;
      bad += m.seq != expected || m.twice != 2 * expected || m.inverted != ~expected;
    } else {
      const Message* m = ring.front();
      if (m == nullptr) continue;
      bad += m->seq != expected || m->twice != 2 * expected || m->inverted != ~expected;
      ring.pop();
    }
    ++expected;
  }
  producer.join();
  Message extra;
  bad += ring.try_pop(extra);  // nothing may be left over
  return bad;
}

}  // namespace

TEST_CASE("spsc ring: two threads, no loss, no duplicates, in order") {
  SUBCASE("capacity 1: every element hands the slot back and forth") {
    CHECK(run_two_threads(1, 200'000) == 0);
  }
  SUBCASE("capacity 64: frequent full and empty") { CHECK(run_two_threads(64, 2'000'000) == 0); }
  SUBCASE("capacity 4096: mostly streaming") { CHECK(run_two_threads(4096, 2'000'000) == 0); }
}

TEST_CASE("spsc ring: size_approx from a third thread stays within bounds") {
  constexpr std::uint64_t kCount = 500'000;
  SpscRing<std::uint64_t> ring(16);
  std::atomic<bool> done{false};
  std::thread producer([&] {
    for (std::uint64_t i = 0; i < kCount; ++i) {
      while (!ring.try_push(i)) {
      }
    }
  });
  std::thread consumer([&] {
    std::uint64_t out = 0;
    for (std::uint64_t i = 0; i < kCount;) i += ring.try_pop(out);
    done.store(true, std::memory_order_release);
  });
  std::size_t max_seen = 0;
  while (!done.load(std::memory_order_acquire)) {
    const std::size_t size = ring.size_approx();
    max_seen = size > max_seen ? size : max_seen;
  }
  producer.join();
  consumer.join();
  CHECK(max_seen <= ring.capacity());
  CHECK(ring.empty_approx());
}
