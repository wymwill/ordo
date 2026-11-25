#include <doctest/doctest.h>

#include "journal/module.hpp"
#include "matching/module.hpp"

TEST_CASE("journal: module links") { CHECK(lob::journal::module_name() == "journal"); }

TEST_CASE("journal: can reach its dependency matching") {
  CHECK(lob::matching::module_name() == "matching");
}
