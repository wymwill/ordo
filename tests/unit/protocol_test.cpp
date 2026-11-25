#include <doctest/doctest.h>

#include <cstddef>

#include "protocol/messages.hpp"

using namespace lob::protocol;

// messages.hpp static_asserts the sizes; this checks that the header comes first.
TEST_CASE("protocol: every message starts with its header") {
  CHECK(offsetof(NewOrderMsg, header) == 0);
  CHECK(offsetof(CancelMsg, header) == 0);
  CHECK(offsetof(ModifyMsg, header) == 0);
}
