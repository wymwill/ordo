#include "exchange/exchange.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <thread>

#include "core/spsc_ring.hpp"
#include "exchange/affinity.hpp"
#include "matching/matching_engine.hpp"
#include "net/tcp_gateway.hpp"
#include "net/udp_publisher.hpp"
#include "protocol/market_data.hpp"

namespace lob::exchange {
namespace {

inline void cpu_relax() noexcept {
#if defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  asm volatile("yield" ::: "memory");
#endif
}

inline void idle(IdlePolicy policy) noexcept {
  if (policy == IdlePolicy::Yield) {
    std::this_thread::yield();
  } else {
    cpu_relax();
  }
}

/// A counter with one writing thread, on its own cache line so the writes of one thread never
/// slow down another.
struct alignas(kFalseSharingRange) Counter {
  std::atomic<std::uint64_t> value{0};
  void add(std::uint64_t n) noexcept {
    value.store(value.load(std::memory_order_relaxed) + n, std::memory_order_relaxed);
  }
  [[nodiscard]] std::uint64_t get() const noexcept { return value.load(std::memory_order_relaxed); }
};

/// Gateway -> matching: every decoded command goes into the ring, waiting while it is full
/// (backpressure reaches the clients through TCP flow control).
class CommandRingSink final : public net::CommandSink {
 public:
  CommandRingSink(SpscRing<matching::Command>& ring, IdlePolicy policy)
      : ring_(ring), policy_(policy) {}
  void on_command(const matching::Command& command) override {
    while (!ring_.try_push(command)) idle(policy_);
  }

 private:
  SpscRing<matching::Command>& ring_;
  IdlePolicy policy_;
};

/// Matching -> publisher: trades and level updates are public market data; the other events
/// concern one client's order and have no public channel yet.
class MarketDataRingSink {
 public:
  MarketDataRingSink(SpscRing<protocol::MdEvent>& ring, IdlePolicy policy)
      : ring_(ring), policy_(policy) {}
  void on_event(const matching::Trade& trade) { push(trade); }
  void on_event(const matching::LevelUpdate& update) { push(update); }
  template <class E>
  void on_event(const E& /*private event*/) {}

 private:
  void push(const protocol::MdEvent& event) {
    while (!ring_.try_push(event)) idle(policy_);
  }
  SpscRing<protocol::MdEvent>& ring_;
  IdlePolicy policy_;
};

}  // namespace

struct Exchange::Impl {
  ExchangeConfig config;
  SpscRing<matching::Command> commands;
  SpscRing<protocol::MdEvent> market_data;
  CommandRingSink command_sink;
  MarketDataRingSink md_sink;
  net::TcpGateway gateway;
  net::UdpPublisher publisher;
  matching::BasicMatchingEngine<MarketDataRingSink> engine;

  std::atomic<bool> stop_requested{false};
  std::atomic<bool> gateway_done{false};
  std::atomic<bool> matching_done{false};
  bool started = false;
  bool stopped = false;
  std::array<std::thread, 3> threads;

  Counter commands_applied;
  Counter md_sent;
  Counter md_failed;
  std::atomic<unsigned> pinned{0};

  explicit Impl(const ExchangeConfig& cfg)
      : config(cfg),
        commands(cfg.ring_capacity),
        market_data(cfg.ring_capacity),
        command_sink(commands, cfg.idle),
        md_sink(market_data, cfg.idle),
        gateway(cfg.order_port, command_sink),
        publisher(cfg.md_address, cfg.md_port),
        engine(md_sink) {}

  void pin(int cpu) {
    if (pin_current_thread(cpu)) pinned.fetch_add(1, std::memory_order_relaxed);
  }

  void gateway_loop() {
    pin(config.gateway_cpu);
    while (!stop_requested.load(std::memory_order_relaxed)) {
      if (gateway.poll() == 0) idle(config.idle);
    }
    gateway_done.store(true, std::memory_order_release);
  }

  void matching_loop() {
    pin(config.matching_cpu);
    for (;;) {
      if (matching::Command* command = commands.front()) {
        engine.apply(*command);
        commands.pop();
        commands_applied.add(1);
      } else if (gateway_done.load(std::memory_order_acquire)) {
        // The gateway's last push happened before its done flag: one more look drains it.
        if (commands.front() == nullptr) break;
      } else {
        idle(config.idle);
      }
    }
    matching_done.store(true, std::memory_order_release);
  }

  void publisher_loop() {
    pin(config.publisher_cpu);
    std::array<std::byte, protocol::kMaxMdMessageSize> buffer{};
    SeqNum seq = 1;
    for (;;) {
      if (protocol::MdEvent* event = market_data.front()) {
        const std::size_t size = protocol::encode_market_data(*event, seq++, buffer);
        market_data.pop();
        if (publisher.publish({buffer.data(), size})) {
          md_sent.add(1);
        } else {
          md_failed.add(1);
        }
      } else if (matching_done.load(std::memory_order_acquire)) {
        if (market_data.front() == nullptr) break;
      } else {
        idle(config.idle);
      }
    }
  }
};

Exchange::Exchange(const ExchangeConfig& config) : impl_(std::make_unique<Impl>(config)) {}

Exchange::~Exchange() { stop(); }

void Exchange::start() {
  if (impl_->started) throw std::logic_error("Exchange::start called twice");
  impl_->started = true;
  // Downstream first, so no stage waits for a thread that does not exist yet.
  impl_->threads[2] = std::thread([this] { impl_->publisher_loop(); });
  impl_->threads[1] = std::thread([this] { impl_->matching_loop(); });
  impl_->threads[0] = std::thread([this] { impl_->gateway_loop(); });
}

void Exchange::stop() {
  if (!impl_->started || impl_->stopped) return;
  impl_->stopped = true;
  impl_->stop_requested.store(true, std::memory_order_relaxed);
  for (std::thread& t : impl_->threads) t.join();  // gateway, then matching, then publisher
}

std::uint16_t Exchange::order_port() const noexcept { return impl_->gateway.port(); }

ExchangeStats Exchange::stats() const noexcept {
  return {.commands = impl_->commands_applied.get(),
          .md_messages = impl_->md_sent.get(),
          .publish_failures = impl_->md_failed.get(),
          .pinned_threads = impl_->pinned.load(std::memory_order_relaxed)};
}

}  // namespace lob::exchange
