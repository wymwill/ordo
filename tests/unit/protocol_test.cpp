#include <doctest/doctest.h>

#include "matching/module.hpp"
#include "protocol/module.hpp"

TEST_CASE("protocol: module links") { CHECK(lob::protocol::module_name() == "protocol"); }

TEST_CASE("protocol: can reach its dependency matching") {
  CHECK(lob::matching::module_name() == "matching");
}
