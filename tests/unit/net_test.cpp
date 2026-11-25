#include <doctest/doctest.h>

#include "net/module.hpp"
#include "protocol/module.hpp"

TEST_CASE("net: module links") { CHECK(lob::net::module_name() == "net"); }

TEST_CASE("net: can reach its dependency protocol") {
  CHECK(lob::protocol::module_name() == "protocol");
}
