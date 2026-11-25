#include <doctest/doctest.h>

#include <type_traits>

#include "net/tcp_gateway.hpp"
#include "net/udp_publisher.hpp"

// M7 adds loopback tests.
TEST_CASE("net: CommandSink is an interface") {
  static_assert(std::is_abstract_v<lob::net::CommandSink>);
  CHECK(true);
}
