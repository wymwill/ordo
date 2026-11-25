#include <doctest/doctest.h>

#include "matching/module.hpp"
#include "risk/module.hpp"

TEST_CASE("risk: module links") { CHECK(lob::risk::module_name() == "risk"); }

TEST_CASE("risk: can reach its dependency matching") {
  CHECK(lob::matching::module_name() == "matching");
}
