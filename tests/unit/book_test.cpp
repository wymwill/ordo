#include <doctest/doctest.h>

#include "book/module.hpp"
#include "core/module.hpp"

TEST_CASE("book: module links") { CHECK(lob::book::module_name() == "book"); }

TEST_CASE("book: can reach its dependency core") { CHECK(lob::core::module_name() == "core"); }
