#include <doctest/doctest.h>

#include "book/module.hpp"
#include "matching/module.hpp"

TEST_CASE("matching: module links") { CHECK(lob::matching::module_name() == "matching"); }

TEST_CASE("matching: can reach its dependency book") { CHECK(lob::book::module_name() == "book"); }
