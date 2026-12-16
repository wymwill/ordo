// Tick-to-trade latency through the whole exchange: a client sends an order over TCP and waits
// for the trade it causes to arrive as a market-data datagram over UDP.
//
//   bench_tick_to_trade [--samples N] [--warmup W] [--cpus G,M,P] [--yield] [--out FILE]
//
// Each sample: the client rests a 1-lot sell at 1000 and waits for its level update, then reads
// the clock, sends a crossing 1-lot buy, and reads the clock again when the Trade datagram for
// that buy arrives. The path is client send() -> loopback TCP -> gateway thread (poll, decode)
// -> SPSC ring -> matching thread -> SPSC ring -> publisher thread (encode, send) -> loopback UDP
// -> client recv(). One order is in flight at a time, so this is the unloaded latency of one
// order, not a throughput test. The client and the exchange threads busy-poll; the kernel's
// loopback network stack is part of every sample.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cinttypes>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

#include "environment.hpp"
#include "exchange/affinity.hpp"
#include "exchange/exchange.hpp"
#include "protocol/codec.hpp"
#include "protocol/market_data.hpp"
#include "protocol/messages.hpp"

namespace {

using bench::appendf;
using bench::Clock;
using lob::OrderId;
using lob::SeqNum;
using lob::Side;
namespace matching = lob::matching;
namespace protocol = lob::protocol;

[[noreturn]] void fail(const char* what) {
  std::fprintf(stderr, "bench_tick_to_trade: %s (errno %d)\n", what, errno);
  std::exit(1);
}

struct Options {
  std::size_t samples = 100'000;
  std::size_t warmup = 10'000;
  int cpus[3] = {-1, -1, -1};
  bool yield = false;
  const char* out = nullptr;
};

bool parse_args(int argc, char** argv, Options& opt) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool has_value = i + 1 < argc;
    if (arg == "--samples" && has_value) {
      opt.samples = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--warmup" && has_value) {
      opt.warmup = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--cpus" && has_value) {
      if (std::sscanf(argv[++i], "%d,%d,%d", &opt.cpus[0], &opt.cpus[1], &opt.cpus[2]) != 3) {
        return false;
      }
    } else if (arg == "--yield") {
      opt.yield = true;
    } else if (arg == "--out" && has_value) {
      opt.out = argv[++i];
    } else {
      return false;
    }
  }
  return opt.samples > 0;
}

/// Market-data receiver on 127.0.0.1, read with non-blocking busy polling.
class MdClient {
 public:
  MdClient() {
    fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd_ < 0) fail("udp socket");
    const int rcvbuf = 4 << 20;
    ::setsockopt(fd_, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(fd_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) fail("udp bind");
    socklen_t len = sizeof(addr);
    if (::getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len) < 0) fail("getsockname");
    port_ = ntohs(addr.sin_port);
  }
  ~MdClient() { ::close(fd_); }
  MdClient(const MdClient&) = delete;
  MdClient& operator=(const MdClient&) = delete;

  [[nodiscard]] std::uint16_t port() const { return port_; }

  /// The next market-data event; exits on a timeout, a malformed datagram or a sequence gap.
  protocol::MdEvent next() {
    const std::size_t n = next_raw();
    const protocol::MdDecodeResult r = protocol::decode_market_data({buf_.data(), n});
    if (r.status != protocol::DecodeStatus::Ok) fail("malformed market data");
    if (r.seq != next_seq_) fail("market-data sequence gap");
    ++next_seq_;
    return r.event;
  }

  /// Busy-polls for the next datagram and returns its size; exits after a 2 s timeout.
  std::size_t next_raw() {
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    for (;;) {
      const ssize_t n = ::recv(fd_, buf_.data(), buf_.size(), MSG_DONTWAIT);
      if (n > 0) return static_cast<std::size_t>(n);
      if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) fail("udp recv");
      if (Clock::now() > deadline) fail("timed out waiting for market data");
    }
  }

 private:
  int fd_ = -1;
  std::uint16_t port_ = 0;
  SeqNum next_seq_ = 1;
  std::array<std::byte, 2048> buf_{};
};

/// Order-entry connection with Nagle off, so each message leaves immediately.
class OrderClient {
 public:
  explicit OrderClient(std::uint16_t port) {
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd_ < 0) fail("tcp socket");
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (::connect(fd_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
      fail("tcp connect");
    }
    const int one = 1;
    ::setsockopt(fd_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
  }
  ~OrderClient() { ::close(fd_); }
  OrderClient(const OrderClient&) = delete;
  OrderClient& operator=(const OrderClient&) = delete;

  void send(const matching::Command& command) {
    std::array<std::byte, 64> buf{};
    const std::size_t size = protocol::encode(command, seq_++, buf);
    if (::send(fd_, buf.data(), size, 0) != static_cast<ssize_t>(size)) fail("tcp send");
  }

 private:
  int fd_ = -1;
  SeqNum seq_ = 1;
};

matching::NewOrder limit(OrderId id, Side side) {
  return {.id = id,
          .client = 1,
          .side = side,
          .type = matching::OrderType::Limit,
          .price = 1000,
          .qty = 1};
}

void expect_level(MdClient& md, std::uint64_t total_qty) {
  const protocol::MdEvent event = md.next();
  const auto* update = std::get_if<matching::LevelUpdate>(&event);
  if (update == nullptr || update->side != Side::Sell || update->price != 1000 ||
      update->total_qty != total_qty) {
    fail("unexpected market-data event (want a level update)");
  }
}

double percentile(const std::vector<std::int64_t>& sorted, double p) {
  const auto rank = static_cast<std::size_t>(p / 100.0 * static_cast<double>(sorted.size() - 1));
  return static_cast<double>(sorted[rank]);
}

/// Every sample: send a crossing order, wait for its Trade. Returns the samples in ns.
std::vector<std::int64_t> run_exchange(const Options& opt, lob::exchange::ExchangeStats& stats,
                                       double& run_s) {
  MdClient md;
  lob::exchange::ExchangeConfig cfg;
  cfg.order_port = 0;
  cfg.md_address = "127.0.0.1";
  cfg.md_port = md.port();
  cfg.gateway_cpu = opt.cpus[0];
  cfg.matching_cpu = opt.cpus[1];
  cfg.publisher_cpu = opt.cpus[2];
  cfg.idle = opt.yield ? lob::exchange::IdlePolicy::Yield : lob::exchange::IdlePolicy::Spin;
  lob::exchange::Exchange exchange(cfg);
  exchange.start();
  OrderClient orders(exchange.order_port());

  const std::size_t total = opt.warmup + opt.samples;
  std::vector<std::int64_t> ns;
  ns.reserve(opt.samples);
  const auto run_start = Clock::now();
  for (std::size_t i = 0; i < total; ++i) {
    const OrderId sell_id = 2 * i + 1;
    const OrderId buy_id = 2 * i + 2;
    orders.send(limit(sell_id, Side::Sell));
    expect_level(md, 1);

    const auto t0 = Clock::now();
    orders.send(limit(buy_id, Side::Buy));
    const protocol::MdEvent event = md.next();
    const auto t1 = Clock::now();
    const auto* trade = std::get_if<matching::Trade>(&event);
    if (trade == nullptr || trade->aggressor_id != buy_id || trade->resting_id != sell_id ||
        trade->qty != 1) {
      fail("unexpected market-data event (want the trade)");
    }
    expect_level(md, 0);
    if (i >= opt.warmup) {
      ns.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
  }
  run_s = std::chrono::duration<double>(Clock::now() - run_start).count();
  exchange.stop();
  stats = exchange.stats();
  if (stats.commands != 2 * total || stats.md_messages != 3 * total ||
      stats.publish_failures != 0) {
    fail("exchange counters do not match the orders sent");
  }
  return ns;
}

/// The same sockets with nothing in between: one thread busy-reads each 48-byte message from
/// TCP and immediately sends a 48-byte datagram. The floor set by the loopback network stack.
std::vector<std::int64_t> run_socket_baseline(const Options& opt) {
  MdClient md;
  const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (listener < 0 ||
      ::bind(listener, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0 ||
      ::listen(listener, 1) < 0) {
    fail("baseline listen");
  }
  socklen_t len = sizeof(addr);
  ::getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len);

  std::atomic<bool> stop{false};
  std::thread echo([&] {
    lob::exchange::pin_current_thread(opt.cpus[0]);
    const int conn = ::accept(listener, nullptr, nullptr);
    const int out = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(md.port());
    if (conn < 0 || out < 0 || ::connect(out, reinterpret_cast<const sockaddr*>(&to), sizeof(to))) {
      fail("baseline echo setup");
    }
    std::array<std::byte, sizeof(protocol::NewOrderMsg)> msg{};
    std::size_t have = 0;
    while (!stop.load(std::memory_order_relaxed)) {
      const ssize_t n = ::recv(conn, msg.data() + have, msg.size() - have, MSG_DONTWAIT);
      if (n > 0) have += static_cast<std::size_t>(n);
      if (have == msg.size()) {
        if (::send(out, msg.data(), msg.size(), 0) != static_cast<ssize_t>(msg.size())) {
          fail("baseline udp send");
        }
        have = 0;
      }
    }
    ::close(out);
    ::close(conn);
  });

  OrderClient orders(ntohs(addr.sin_port));
  const std::size_t total = opt.warmup + opt.samples;
  std::vector<std::int64_t> ns;
  ns.reserve(opt.samples);
  for (std::size_t i = 0; i < total; ++i) {
    const auto t0 = Clock::now();
    orders.send(limit(i + 1, Side::Buy));
    if (md.next_raw() != sizeof(protocol::NewOrderMsg)) fail("baseline datagram size");
    const auto t1 = Clock::now();
    if (i >= opt.warmup) {
      ns.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    }
  }
  stop.store(true, std::memory_order_relaxed);
  echo.join();
  ::close(listener);
  return ns;
}

struct Summary {
  double p50, p90, p99, p999, max, mean;
};

Summary summarize(std::vector<std::int64_t> ns) {
  std::sort(ns.begin(), ns.end());
  double mean = 0;
  for (const std::int64_t v : ns) mean += static_cast<double>(v);
  mean /= static_cast<double>(ns.size());
  return {percentile(ns, 50) / 1e3,
          percentile(ns, 90) / 1e3,
          percentile(ns, 99) / 1e3,
          percentile(ns, 99.9) / 1e3,
          static_cast<double>(ns.back()) / 1e3,
          mean / 1e3};
}

void append_row(std::string& report, const char* name, const Summary& s) {
  appendf(report, "| %s | %.2f µs | %.2f µs | %.2f µs | %.2f µs | %.2f µs | %.2f µs |\n", name,
          s.p50, s.p90, s.p99, s.p999, s.max, s.mean);
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  if (!parse_args(argc, argv, opt)) {
    std::fprintf(stderr,
                 "usage: %s [--samples N] [--warmup W] [--cpus G,M,P] [--yield] [--out FILE]\n",
                 argv[0]);
    return 2;
  }
  std::signal(SIGPIPE, SIG_IGN);
  lob::exchange::pin_current_thread(-1);  // QoS on macOS; the client thread is not pinned

  const bench::ClockInfo clock = bench::measure_clock();
  lob::exchange::ExchangeStats stats;
  double run_s = 0;
  const Summary exchange = summarize(run_exchange(opt, stats, run_s));
  const Summary baseline = summarize(run_socket_baseline(opt));

  std::string report;
  appendf(report, "# Tick-to-trade latency\n\n");
  appendf(report, "- Machine: %s\n", bench::cpu_name().c_str());
  appendf(report, "- Compiler: %s\n", bench::compiler_name().c_str());
  appendf(report, "- Commit: %s\n", bench::git_commit().c_str());
  appendf(report, "- Clock: resolution %.1f ns, read cost %.1f ns\n", clock.resolution_ns,
          clock.read_cost_ns);
  appendf(report, "- Threads: gateway, matching, publisher %s; idle policy %s; pinned %u of 3%s\n",
          opt.cpus[0] >= 0 ? "on requested cores" : "not pinned", opt.yield ? "yield" : "spin",
          stats.pinned_threads,
          lob::exchange::thread_pinning_supported() ? "" : " (this OS cannot pin threads)");
  appendf(report, "- Samples: %zu after %zu warm-up round trips each (exchange run %.1f s)\n\n",
          opt.samples, opt.warmup, run_s);
  appendf(report, "Client send() of an order until the datagram it causes is received:\n\n");
  appendf(report, "| Path | p50 | p90 | p99 | p99.9 | max | mean |\n");
  appendf(report, "|---|---:|---:|---:|---:|---:|---:|\n");
  append_row(report, "exchange: gateway -> matching -> publisher, Trade datagram", exchange);
  append_row(report, "socket baseline: one thread, TCP read -> UDP send", baseline);
  appendf(report, "\nExchange minus baseline at p50: %.2f µs\n", exchange.p50 - baseline.p50);
  std::fputs(report.c_str(), stdout);

  if (opt.out != nullptr) {
    FILE* f = std::fopen(opt.out, "w");
    if (f == nullptr) fail("cannot open --out file");
    std::fputs(report.c_str(), f);
    std::fclose(f);
  }
  return 0;
}
