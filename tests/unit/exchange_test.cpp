#include <doctest/doctest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <thread>
#include <variant>

#include "exchange/affinity.hpp"
#include "exchange/exchange.hpp"
#include "protocol/codec.hpp"
#include "protocol/market_data.hpp"

using namespace lob;
using namespace lob::exchange;
using namespace std::chrono_literals;

namespace {

[[maybe_unused]] const bool kIgnoreSigpipe = [] {
  std::signal(SIGPIPE, SIG_IGN);
  return true;
}();

/// Market-data receiver on 127.0.0.1 with a receive timeout.
class MdReceiver {
 public:
  MdReceiver() {
    REQUIRE(fd_ >= 0);
    const int rcvbuf = 4 << 20;
    ::setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    REQUIRE(::bind(fd_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
    socklen_t len = sizeof(addr);
    REQUIRE(::getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
    port_ = ntohs(addr.sin_port);
    timeval tv{.tv_sec = 2, .tv_usec = 0};
    ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  }
  ~MdReceiver() { ::close(fd_); }
  MdReceiver(const MdReceiver&) = delete;
  MdReceiver& operator=(const MdReceiver&) = delete;

  [[nodiscard]] std::uint16_t port() const { return port_; }

  /// The next datagram decoded, or nullopt after the timeout or for a malformed datagram.
  std::optional<protocol::MdDecodeResult> next() {
    std::array<std::byte, 2048> buf{};
    const ssize_t n = ::recv(fd_, buf.data(), buf.size(), 0);
    if (n <= 0) return std::nullopt;
    const auto r = protocol::decode_market_data({buf.data(), static_cast<std::size_t>(n)});
    if (r.status != protocol::DecodeStatus::Ok || r.consumed != static_cast<std::size_t>(n)) {
      return std::nullopt;
    }
    return r;
  }

 private:
  int fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
  std::uint16_t port_ = 0;
};

class OrderClient {
 public:
  explicit OrderClient(std::uint16_t port) {
    REQUIRE(fd_ >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    REQUIRE(::connect(fd_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
    const int one = 1;
    ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  }
  ~OrderClient() { ::close(fd_); }
  OrderClient(const OrderClient&) = delete;
  OrderClient& operator=(const OrderClient&) = delete;

  void send(const matching::Command& command) {
    std::array<std::byte, 64> buf{};
    const std::size_t size = protocol::encode(command, seq_++, buf);
    REQUIRE(size > 0);
    REQUIRE(::send(fd_, buf.data(), size, 0) == static_cast<ssize_t>(size));
  }

 private:
  int fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
  SeqNum seq_ = 1;
};

ExchangeConfig test_config(std::uint16_t md_port) {
  ExchangeConfig cfg;
  cfg.order_port = 0;
  cfg.md_address = "127.0.0.1";
  cfg.md_port = md_port;
  cfg.ring_capacity = 64;
  cfg.idle = IdlePolicy::Yield;  // tests share the machine with other tests
  return cfg;
}

matching::NewOrder limit(OrderId id, Side side, Price price, Qty qty) {
  return {.id = id,
          .client = 1,
          .side = side,
          .type = matching::OrderType::Limit,
          .price = price,
          .qty = qty};
}

/// Waits until `done()` or a timeout; returns done().
template <class Fn>
bool wait_for(Fn done) {
  const auto deadline = std::chrono::steady_clock::now() + 5s;
  while (!done() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(1ms);
  return done();
}

}  // namespace

TEST_CASE("affinity: no core requested pins nothing") { CHECK_FALSE(pin_current_thread(-1)); }

TEST_CASE("affinity: pinning works where the OS supports it") {
  std::thread t([] {
    const bool pinned = pin_current_thread(0);
    CHECK(pinned == thread_pinning_supported());
    CHECK_FALSE(pin_current_thread(1 << 20));  // no such core
  });
  t.join();
}

TEST_CASE("exchange: construction binds a port and starts nothing") {
  MdReceiver md;
  Exchange exchange(test_config(md.port()));
  CHECK(exchange.order_port() != 0);
  const ExchangeStats s = exchange.stats();
  CHECK(s.commands == 0);
  CHECK(s.md_messages == 0);
  exchange.stop();  // never started: no-op
}

TEST_CASE("exchange: invalid configuration is rejected") {
  MdReceiver md;
  ExchangeConfig cfg = test_config(md.port());
  cfg.ring_capacity = 100;
  CHECK_THROWS_AS(Exchange{cfg}, std::invalid_argument);
  cfg = test_config(md.port());
  cfg.md_address = "not-an-address";
  CHECK_THROWS_AS(Exchange{cfg}, std::invalid_argument);
}

TEST_CASE("exchange: start twice throws, stop is idempotent") {
  MdReceiver md;
  Exchange exchange(test_config(md.port()));
  exchange.start();
  CHECK_THROWS_AS(exchange.start(), std::logic_error);
  exchange.stop();
  exchange.stop();
}

TEST_CASE("exchange: a crossing order is published as trade and level updates, in sequence") {
  MdReceiver md;
  Exchange exchange(test_config(md.port()));
  exchange.start();
  OrderClient client(exchange.order_port());

  client.send(limit(1, Side::Sell, 100, 10));
  client.send(limit(2, Side::Buy, 101, 4));

  const auto first = md.next();
  const auto second = md.next();
  const auto third = md.next();
  REQUIRE(first);
  REQUIRE(second);
  REQUIRE(third);
  CHECK(first->seq == 1);
  CHECK(second->seq == 2);
  CHECK(third->seq == 3);
  CHECK(first->event == protocol::MdEvent{matching::LevelUpdate{
                            .side = Side::Sell, .price = 100, .total_qty = 10}});
  CHECK(second->event == protocol::MdEvent{matching::Trade{.aggressor_id = 2,
                                                           .resting_id = 1,
                                                           .aggressor_side = Side::Buy,
                                                           .price = 100,
                                                           .qty = 4}});
  CHECK(third->event ==
        protocol::MdEvent{matching::LevelUpdate{.side = Side::Sell, .price = 100, .total_qty = 6}});

  exchange.stop();
  const ExchangeStats s = exchange.stats();
  CHECK(s.commands == 2);
  CHECK(s.md_messages == 3);
  CHECK(s.publish_failures == 0);
}

TEST_CASE("exchange: events about one client's order are not market data") {
  MdReceiver md;
  Exchange exchange(test_config(md.port()));
  exchange.start();
  OrderClient client(exchange.order_port());

  client.send(matching::CancelOrder{.id = 99});  // rejected: unknown id
  client.send(limit(1, Side::Buy, 0, 5));        // rejected: invalid price
  client.send(limit(2, Side::Buy, 95, 5));       // accepted and rests

  const auto first = md.next();
  REQUIRE(first);
  CHECK(first->seq == 1);
  CHECK(first->event ==
        protocol::MdEvent{matching::LevelUpdate{.side = Side::Buy, .price = 95, .total_qty = 5}});
  CHECK(wait_for([&] { return exchange.stats().commands == 3; }));
  exchange.stop();
  CHECK(exchange.stats().md_messages == 1);
}

TEST_CASE("exchange: a burst larger than the rings arrives complete and in order") {
  // 64-slot rings and 1000 commands: both rings fill and every stage has to wait for the next.
  constexpr int kOrders = 1000;
  MdReceiver md;
  Exchange exchange(test_config(md.port()));
  exchange.start();
  OrderClient client(exchange.order_port());
  for (int i = 0; i < kOrders; ++i) {
    client.send(limit(static_cast<OrderId>(i + 1), Side::Sell, 1000 + i, 1));
  }
  for (int i = 0; i < kOrders; ++i) {
    const auto r = md.next();
    REQUIRE(r);
    CHECK(r->seq == static_cast<SeqNum>(i + 1));
    const auto* update = std::get_if<matching::LevelUpdate>(&r->event);
    REQUIRE(update != nullptr);
    CHECK(update->price == 1000 + i);
  }
  exchange.stop();
  const ExchangeStats s = exchange.stats();
  CHECK(s.commands == kOrders);
  CHECK(s.md_messages == kOrders);
  CHECK(s.publish_failures == 0);
}

TEST_CASE("exchange: stop drains commands already read") {
  MdReceiver md;
  Exchange exchange(test_config(md.port()));
  exchange.start();
  OrderClient client(exchange.order_port());
  for (int i = 0; i < 200; ++i) {
    client.send(limit(static_cast<OrderId>(i + 1), Side::Buy, 500 - i, 1));
  }
  REQUIRE(wait_for([&] { return exchange.stats().commands == 200; }));
  exchange.stop();
  CHECK(exchange.stats().md_messages == 200);
}
