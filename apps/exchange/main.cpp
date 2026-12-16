// Exchange process: TCP order entry -> matching -> UDP market data, one thread per stage.
//
//   exchange [--port P] [--md ADDRESS:PORT] [--cpus G,M,P] [--ring N] [--yield]
//
// Defaults: orders on TCP 9000, market data to multicast 239.1.1.1:31001, threads not pinned,
// idle threads spin. --cpus pins the gateway, matching and publisher threads on Linux; macOS
// cannot bind threads to cores, so there it only raises their QoS class. Runs until SIGINT or
// SIGTERM, then drains and prints counters.

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <string_view>
#include <thread>

#include "exchange/affinity.hpp"
#include "exchange/exchange.hpp"

namespace {

volatile std::sig_atomic_t g_stop = 0;

void on_signal(int) { g_stop = 1; }

bool parse_port(std::string_view text, std::uint16_t& port) {
  const std::string s(text);
  char* end = nullptr;
  const long value = std::strtol(s.c_str(), &end, 10);
  if (end == s.c_str() || *end != '\0' || value < 0 || value > 65535) return false;
  port = static_cast<std::uint16_t>(value);
  return true;
}

bool parse_args(int argc, char** argv, lob::exchange::ExchangeConfig& cfg) {
  cfg.order_port = 9000;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool has_value = i + 1 < argc;
    if (arg == "--port" && has_value) {
      if (!parse_port(argv[++i], cfg.order_port)) return false;
    } else if (arg == "--md" && has_value) {
      const std::string_view value = argv[++i];
      const auto colon = value.rfind(':');
      if (colon == std::string_view::npos) return false;
      cfg.md_address = std::string(value.substr(0, colon));
      if (!parse_port(value.substr(colon + 1), cfg.md_port)) return false;
    } else if (arg == "--cpus" && has_value) {
      if (std::sscanf(argv[++i], "%d,%d,%d", &cfg.gateway_cpu, &cfg.matching_cpu,
                      &cfg.publisher_cpu) != 3) {
        return false;
      }
    } else if (arg == "--ring" && has_value) {
      cfg.ring_capacity = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--yield") {
      cfg.idle = lob::exchange::IdlePolicy::Yield;
    } else {
      return false;
    }
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  lob::exchange::ExchangeConfig cfg;
  if (!parse_args(argc, argv, cfg)) {
    std::fprintf(stderr,
                 "usage: %s [--port P] [--md ADDRESS:PORT] [--cpus G,M,P] [--ring N] [--yield]\n",
                 argv[0]);
    return 2;
  }
  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
  std::signal(SIGPIPE, SIG_IGN);

  try {
    lob::exchange::Exchange exchange(cfg);
    exchange.start();
    std::printf("exchange: orders on TCP port %u, market data to %s:%u\n", exchange.order_port(),
                cfg.md_address.c_str(), cfg.md_port);
    if (cfg.gateway_cpu >= 0 && !lob::exchange::thread_pinning_supported()) {
      std::printf("exchange: this OS cannot pin threads to cores; --cpus only raises QoS\n");
    }
    std::fflush(stdout);
    while (g_stop == 0) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    exchange.stop();
    const lob::exchange::ExchangeStats s = exchange.stats();
    std::printf(
        "exchange: %llu commands, %llu market-data messages, %llu send failures, %u "
        "threads pinned\n",
        static_cast<unsigned long long>(s.commands), static_cast<unsigned long long>(s.md_messages),
        static_cast<unsigned long long>(s.publish_failures), s.pinned_threads);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "exchange: %s\n", e.what());
    return 1;
  }
  return 0;
}
