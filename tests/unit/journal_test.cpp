#include <doctest/doctest.h>

#include <type_traits>

#include "journal/journal.hpp"

// M5 adds the real tests (write, kill, reread, compare hashes).
TEST_CASE("journal: commands are plain data that can be written as bytes") {
  static_assert(std::is_trivially_copyable_v<lob::matching::NewOrder>);
  static_assert(std::is_trivially_copyable_v<lob::matching::CancelOrder>);
  static_assert(std::is_trivially_copyable_v<lob::matching::ModifyOrder>);
  CHECK(true);
}
