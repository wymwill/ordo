#include <doctest/doctest.h>

#include "book/module.hpp"
#include "feed/module.hpp"

TEST_CASE("feed: module links") { CHECK(lob::feed::module_name() == "feed"); }

TEST_CASE("feed: can reach its dependency book") { CHECK(lob::book::module_name() == "book"); }
