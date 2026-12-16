#include <doctest/doctest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <type_traits>
#include <variant>
#include <vector>

#include "net/tcp_gateway.hpp"
#include "net/udp_publisher.hpp"
#include "protocol/codec.hpp"

using namespace lob;
using namespace lob::net;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::byte>;

// A write to a closed socket should fail a check with context, not kill the test binary.
[[maybe_unused]] const bool kIgnoreSigpipe = [] {
  std::signal(SIGPIPE, SIG_IGN);
  return true;
}();

#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

struct RecordingSink final : CommandSink {
  std::vector<matching::Command> commands;
  void on_command(const matching::Command& command) override { commands.push_back(command); }
};

matching::Command order(OrderId id) {
  return matching::NewOrder{.id = id,
                            .client = 1,
                            .side = Side::Buy,
                            .type = matching::OrderType::Limit,
                            .price = 100,
                            .qty = 10};
}

Bytes encode(const matching::Command& command, SeqNum seq) {
  Bytes out(64);
  out.resize(protocol::encode(command, seq, out));
  return out;
}

void append(Bytes& to, const Bytes& more) { to.insert(to.end(), more.begin(), more.end()); }

void set_timeout(int fd, int option, std::chrono::milliseconds ms) {
  timeval tv{};
  tv.tv_sec = static_cast<decltype(tv.tv_sec)>(ms.count() / 1000);
  tv.tv_usec = static_cast<decltype(tv.tv_usec)>((ms.count() % 1000) * 1000);
  ::setsockopt(fd, SOL_SOCKET, option, &tv, sizeof(tv));
}

/// Blocking TCP client on 127.0.0.1.
class Client {
 public:
  explicit Client(std::uint16_t port) : fd_(::socket(AF_INET, SOCK_STREAM, 0)) {
    REQUIRE(fd_ >= 0);
    const int one = 1;
    ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
#if defined(SO_NOSIGPIPE)
    ::setsockopt(fd_, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    REQUIRE(::connect(fd_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
  }
  ~Client() { close(); }
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;

  /// Sends every byte (blocking). Safe to call from a helper thread.
  [[nodiscard]] bool try_send(const Bytes& bytes) const {
    std::size_t sent = 0;
    while (sent < bytes.size()) {
      const ssize_t n = ::send(fd_, bytes.data() + sent, bytes.size() - sent, kSendFlags);
      if (n <= 0) return false;
      sent += static_cast<std::size_t>(n);
    }
    return true;
  }

  void send(const Bytes& bytes) const { REQUIRE(try_send(bytes)); }

  /// True once the server has closed the connection (recv returns 0 or a reset).
  [[nodiscard]] bool closed_by_server() const {
    set_timeout(fd_, SO_RCVTIMEO, 2000ms);
    std::byte b{};
    const ssize_t n = ::recv(fd_, &b, 1, 0);
    return n == 0 || (n < 0 && errno == ECONNRESET);
  }

  void close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
  }

 private:
  int fd_ = -1;
};

/// Polls until `done()` or a 2 s deadline. Returns done().
bool pump(TcpGateway& gw, const std::function<bool()>& done) {
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (!done() && std::chrono::steady_clock::now() < deadline) {
    gw.poll();
    std::this_thread::sleep_for(100us);
  }
  return done();
}

/// Polls for a while without a stop condition (lets in-flight bytes arrive).
void settle(TcpGateway& gw) {
  for (int i = 0; i < 50; ++i) {
    gw.poll();
    std::this_thread::sleep_for(1ms);
  }
}

}  // namespace

TEST_CASE("net: CommandSink is an interface") {
  static_assert(std::is_abstract_v<CommandSink>);
  CHECK(true);
}

TEST_CASE("tcp: port 0 binds a free port and starts with no connections") {
  RecordingSink sink;
  TcpGateway gw(0, sink);
  CHECK(gw.port() != 0);
  CHECK(gw.connection_count() == 0);
  CHECK(gw.poll() == 0);
}

TEST_CASE("tcp: one message is delivered and counted") {
  RecordingSink sink;
  TcpGateway gw(0, sink);
  Client client(gw.port());
  client.send(encode(order(1), 1));
  std::size_t delivered = 0;
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (delivered == 0 && std::chrono::steady_clock::now() < deadline) delivered += gw.poll();
  CHECK(delivered == 1);
  CHECK(gw.connection_count() == 1);
  REQUIRE(sink.commands.size() == 1);
  CHECK(sink.commands[0] == order(1));
}

TEST_CASE("tcp: a burst of messages arrives complete and in order") {
  RecordingSink sink;
  TcpGateway gw(0, sink);
  Client client(gw.port());
  constexpr std::size_t kCount = 20'000;  // ~1 MB: several reads, several polls
  Bytes stream;
  for (std::size_t i = 0; i < kCount; ++i) {
    const SeqNum seq = i + 1;
    switch (i % 3) {
      case 0:
        append(stream, encode(order(i), seq));
        break;
      case 1:
        append(stream, encode(matching::CancelOrder{.id = i}, seq));
        break;
      default:
        append(stream, encode(matching::ModifyOrder{.id = i, .new_price = 5, .new_qty = 1}, seq));
    }
  }
  bool sent = false;
  std::thread writer([&] { sent = client.try_send(stream); });
  const bool all = pump(gw, [&] { return sink.commands.size() == kCount; });
  writer.join();
  CHECK(sent);
  REQUIRE(all);
  for (std::size_t i = 0; i < kCount; ++i) {
    const auto id = std::visit([](const auto& c) { return c.id; }, sink.commands[i]);
    REQUIRE(id == i);
  }
  CHECK(gw.connection_count() == 1);
}

TEST_CASE("tcp: a message split across reads is delivered once, when complete") {
  RecordingSink sink;
  TcpGateway gw(0, sink);
  Client client(gw.port());
  Bytes two = encode(order(7), 1);
  append(two, encode(order(8), 2));

  // First message plus 5 bytes of the second, then one byte at a time.
  const std::size_t first_cut = sizeof(protocol::NewOrderMsg) + 5;
  client.send(Bytes(two.begin(), two.begin() + static_cast<std::ptrdiff_t>(first_cut)));
  REQUIRE(pump(gw, [&] { return sink.commands.size() == 1; }));
  for (std::size_t i = first_cut; i + 1 < two.size(); ++i) {
    client.send(Bytes{two[i]});
  }
  settle(gw);
  CHECK(sink.commands.size() == 1);  // the second message is still incomplete
  client.send(Bytes{two.back()});
  REQUIRE(pump(gw, [&] { return sink.commands.size() == 2; }));
  CHECK(sink.commands[0] == order(7));
  CHECK(sink.commands[1] == order(8));
}

TEST_CASE("tcp: each connection has its own sequence and buffer") {
  RecordingSink sink;
  TcpGateway gw(0, sink);
  Client a(gw.port());
  Client b(gw.port());
  const Bytes a1 = encode(order(101), 1);
  const Bytes b1 = encode(order(201), 1);
  // Interleave half messages from both connections.
  a.send(Bytes(a1.begin(), a1.begin() + 20));
  b.send(Bytes(b1.begin(), b1.begin() + 30));
  settle(gw);
  CHECK(sink.commands.empty());
  CHECK(gw.connection_count() == 2);
  a.send(Bytes(a1.begin() + 20, a1.end()));
  b.send(Bytes(b1.begin() + 30, b1.end()));
  b.send(encode(order(202), 2));
  REQUIRE(pump(gw, [&] { return sink.commands.size() == 3; }));
  std::vector<OrderId> from_b;
  for (const auto& c : sink.commands) {
    const OrderId id = std::get<matching::NewOrder>(c).id;
    if (id >= 200) from_b.push_back(id);
  }
  CHECK(from_b == std::vector<OrderId>{201, 202});
}

TEST_CASE("tcp: a sequence gap closes only that connection") {
  RecordingSink sink;
  TcpGateway gw(0, sink);
  Client bad(gw.port());
  Client good(gw.port());
  REQUIRE(pump(gw, [&] { return gw.connection_count() == 2; }));

  Bytes stream = encode(order(1), 1);
  append(stream, encode(order(2), 3));  // gap: 2 is missing
  append(stream, encode(order(3), 4));
  bad.send(stream);
  REQUIRE(pump(gw, [&] { return gw.connection_count() == 1; }));
  CHECK(bad.closed_by_server());
  REQUIRE(sink.commands.size() == 1);  // messages before the gap are delivered
  CHECK(sink.commands[0] == order(1));

  good.send(encode(order(9), 1));
  REQUIRE(pump(gw, [&] { return sink.commands.size() == 2; }));
  CHECK(sink.commands[1] == order(9));
}

TEST_CASE("tcp: the first sequence number must be 1") {
  for (const SeqNum first : {SeqNum{0}, SeqNum{2}}) {
    CAPTURE(first);
    RecordingSink sink;
    TcpGateway gw(0, sink);
    Client client(gw.port());
    REQUIRE(pump(gw, [&] { return gw.connection_count() == 1; }));
    client.send(encode(order(1), first));
    REQUIRE(pump(gw, [&] { return gw.connection_count() == 0; }));
    CHECK(client.closed_by_server());
    CHECK(sink.commands.empty());
  }
}

TEST_CASE("tcp: a malformed message closes the connection") {
  RecordingSink sink;
  TcpGateway gw(0, sink);
  Client client(gw.port());
  REQUIRE(pump(gw, [&] { return gw.connection_count() == 1; }));
  Bytes stream = encode(order(1), 1);
  Bytes bad = encode(order(2), 2);
  bad[10] = std::byte{99};  // unknown message type
  append(stream, bad);
  client.send(stream);
  REQUIRE(pump(gw, [&] { return gw.connection_count() == 0; }));
  CHECK(client.closed_by_server());
  REQUIRE(sink.commands.size() == 1);
  CHECK(sink.commands[0] == order(1));
}

TEST_CASE("tcp: a client disconnect drops its partial message") {
  RecordingSink sink;
  TcpGateway gw(0, sink);
  Client client(gw.port());
  const Bytes msg = encode(order(1), 1);
  client.send(Bytes(msg.begin(), msg.begin() + 10));
  REQUIRE(pump(gw, [&] { return gw.connection_count() == 1; }));
  client.close();
  REQUIRE(pump(gw, [&] { return gw.connection_count() == 0; }));
  CHECK(sink.commands.empty());
}

TEST_CASE("tcp: destroying the gateway closes client connections") {
  RecordingSink sink;
  auto gw = std::make_unique<TcpGateway>(0, sink);
  Client client(gw->port());
  REQUIRE(pump(*gw, [&] { return gw->connection_count() == 1; }));
  gw.reset();
  CHECK(client.closed_by_server());
}

namespace {

/// UDP socket bound to `ip`:0 (or INADDR_ANY), with a receive timeout.
struct UdpReceiver {
  int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
  std::uint16_t port = 0;

  explicit UdpReceiver(in_addr_t ip) {
    REQUIRE(fd >= 0);
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(ip);
    REQUIRE(::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
    socklen_t len = sizeof(addr);
    REQUIRE(::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
    port = ntohs(addr.sin_port);
    set_timeout(fd, SO_RCVTIMEO, 500ms);
  }
  ~UdpReceiver() { ::close(fd); }
  UdpReceiver(const UdpReceiver&) = delete;
  UdpReceiver& operator=(const UdpReceiver&) = delete;

  /// One datagram, or an empty vector after the timeout.
  Bytes receive() const {
    Bytes buf(2048);
    const ssize_t n = ::recv(fd, buf.data(), buf.size(), 0);
    buf.resize(n > 0 ? static_cast<std::size_t>(n) : 0);
    return buf;
  }
};

Bytes pattern(std::size_t size, std::uint8_t seed) {
  Bytes b(size);
  for (std::size_t i = 0; i < size; ++i) b[i] = static_cast<std::byte>(seed + i);
  return b;
}

}  // namespace

TEST_CASE("udp: datagrams reach a unicast loopback receiver intact and in order") {
  UdpReceiver receiver(INADDR_LOOPBACK);
  UdpPublisher publisher("127.0.0.1", receiver.port);
  const std::array<Bytes, 3> datagrams{pattern(1, 1), pattern(48, 2), pattern(1400, 3)};
  for (const Bytes& d : datagrams) CHECK(publisher.publish(d));
  for (const Bytes& d : datagrams) CHECK(receiver.receive() == d);
}

TEST_CASE("udp: an address that is not dotted IPv4 is rejected") {
  CHECK_THROWS_AS(UdpPublisher("not-an-ip", 1234), std::invalid_argument);
  CHECK_THROWS_AS(UdpPublisher("239.1.1", 1234), std::invalid_argument);
}

TEST_CASE("udp: multicast loopback (skipped when multicast is unavailable)") {
  constexpr const char* kGroup = "239.255.42.99";
  UdpReceiver receiver(INADDR_ANY);
  ip_mreq membership{};
  ::inet_pton(AF_INET, kGroup, &membership.imr_multiaddr);
  membership.imr_interface.s_addr = htonl(INADDR_ANY);
  if (::setsockopt(receiver.fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &membership, sizeof(membership)) !=
      0) {
    MESSAGE("skipped: cannot join a multicast group on this host");
    return;
  }
  std::unique_ptr<UdpPublisher> publisher;
  try {
    publisher = std::make_unique<UdpPublisher>(kGroup, receiver.port);
  } catch (const std::system_error& e) {
    MESSAGE("skipped: cannot open a multicast sender on this host: " << e.what());
    return;
  }
  const Bytes d = pattern(64, 9);
  if (!publisher->publish(d)) {
    MESSAGE("skipped: no multicast route on this host");
    return;
  }
  const Bytes got = receiver.receive();
  if (got.empty()) {
    MESSAGE("skipped: multicast datagram was not looped back on this host");
    return;
  }
  CHECK(got == d);
}
