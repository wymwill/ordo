// Throughput of the ITCH 5.0 parser on a synthetic message stream.
//
//   bench_itch [--seed S] [--messages N] [--reps R] [--out FILE]
//
// The stream is built in memory up front in the framing NASDAQ uses for its daily files: each
// message preceded by its 2-byte big-endian length. It is one instrument's order flow, consistent
// with a book (executions, cancels and replaces name live orders), so it can also be applied.
// Three passes over the same bytes, each timed as one batch and repeated R times, interleaved:
//   framing        walk the length prefixes and read each type byte: the floor for this layout
//   parse          framing + parse_itch_message
//   parse + apply  parse + feed::apply into an OrderBook
// GB/s counts every byte of the stream, length prefixes included (1 GB = 10^9 bytes).

#include <algorithm>
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "book/order_book.hpp"
#include "environment.hpp"
#include "feed/itch.hpp"
#include "order_flow.hpp"

namespace {

using namespace lob;
using bench::appendf;
using bench::Clock;

struct Options {
  std::uint64_t seed = 1;
  std::uint64_t messages = 5'000'000;
  int reps = 11;
  std::string out;
};

bool parse_args(int argc, char** argv, Options& opt) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool has_value = i + 1 < argc;
    if (arg == "--seed" && has_value) {
      opt.seed = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--messages" && has_value) {
      opt.messages = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--reps" && has_value) {
      opt.reps = std::atoi(argv[++i]);
    } else if (arg == "--out" && has_value) {
      opt.out = argv[++i];
    } else {
      return false;
    }
  }
  return opt.messages > 0 && opt.reps > 0;
}

// ---- stream generation --------------------------------------------------------------------------

constexpr std::string_view kTypes = "AFECXDUPI";  // the types the generator emits

struct Stream {
  std::vector<std::byte> bytes;
  std::array<std::uint64_t, kTypes.size()> counts{};
  std::uint64_t book_events = 0;
  std::size_t live_orders = 0;  ///< orders resting after the last message
};

class StreamBuilder {
 public:
  StreamBuilder(std::uint64_t seed, std::uint64_t messages) : rng_(seed) {
    stream_.bytes.reserve(messages * 52);
    for (std::uint64_t i = 0; i < messages; ++i) next();
    stream_.live_orders = live_.size();
  }
  Stream take() { return std::move(stream_); }

 private:
  struct Live {
    OrderId id;
    Qty qty;
  };
  static constexpr std::size_t kMinLive = 5'000;
  static constexpr std::size_t kMaxLive = 10'000;

  void next() {
    if (live_.size() < kMinLive) return add();
    const auto roll = rng_.below(100);
    if (roll < 42) return live_.size() < kMaxLive ? add() : remove();
    if (roll < 80) return remove();
    if (roll < 90) return replace();
    if (roll < 96) return reduce(rng_.chance(10) ? 'C' : 'E');
    if (roll < 98) return reduce('X');
    if (roll < 99) return filler('P', 44);
    return filler('I', 50);
  }

  void add() {
    const bool with_mpid = rng_.chance(5);
    const bool buy = rng_.chance(50);
    const Live order{.id = next_id_++, .qty = random_qty()};
    begin(with_mpid ? 'F' : 'A', with_mpid ? 40 : 36);
    put(order.id, 8);
    put(buy ? 'B' : 'S', 1);
    put(order.qty, 4);
    for (const char c : std::string_view{"AAPL    "}) put(static_cast<unsigned char>(c), 1);
    put(random_price(), 4);
    if (with_mpid) put(0x4E534451, 4);  // "NSDQ"
    live_.push_back(order);
    ++stream_.book_events;
  }

  void remove() {
    const std::size_t i = rng_.below(live_.size());
    begin('D', 19);
    put(live_[i].id, 8);
    erase(i);
    ++stream_.book_events;
  }

  void replace() {
    Live& order = live_[rng_.below(live_.size())];
    begin('U', 35);
    put(order.id, 8);
    order = Live{.id = next_id_++, .qty = random_qty()};
    put(order.id, 8);
    put(order.qty, 4);
    put(random_price(), 4);
    ++stream_.book_events;
  }

  void reduce(char type) {
    const std::size_t i = rng_.below(live_.size());
    Live& order = live_[i];
    const auto qty = static_cast<Qty>(1 + rng_.below(order.qty));
    begin(type, type == 'X' ? 23 : type == 'E' ? 31 : 36);
    put(order.id, 8);
    put(qty, 4);
    if (type != 'X') put(rng_.next(), 8);  // match number
    if (type == 'C') {
      put('Y', 1);
      put(random_price(), 4);
    }
    order.qty -= qty;
    if (order.qty == 0) erase(i);
    ++stream_.book_events;
  }

  /// A message that does not change the book; its body is never read.
  void filler(char type, std::size_t length) {
    begin(type, length);
    stream_.bytes.resize(stream_.bytes.size() + length - 11);
  }

  void begin(char type, std::size_t length) {
    ++stream_.counts[kTypes.find(type)];
    put(length, 2);
    put(static_cast<unsigned char>(type), 1);
    put(1, 2);                           // stock locate
    put(0, 2);                           // tracking number
    put(34'200'000'000'000 + ++ts_, 6);  // nanoseconds since midnight
  }

  void put(std::uint64_t value, int width) {
    for (int i = width - 1; i >= 0; --i) {
      stream_.bytes.push_back(static_cast<std::byte>((value >> (8 * i)) & 0xFFU));
    }
  }

  void erase(std::size_t i) {
    live_[i] = live_.back();
    live_.pop_back();
  }

  Qty random_qty() { return static_cast<Qty>(100 * (1 + rng_.below(5))); }
  /// Whole cents within 50 cents of $150. Sides may overlap: the feed book never matches.
  std::uint64_t random_price() { return 1'495'000 + 100 * rng_.below(101); }

  testing::Rng rng_;
  Stream stream_;
  std::vector<Live> live_;
  OrderId next_id_ = 1;
  std::uint64_t ts_ = 0;
};

// ---- passes -------------------------------------------------------------------------------------

/// Calls `handle` with each message, without its length prefix.
template <class Handler>
void for_each_message(std::span<const std::byte> bytes, Handler&& handle) {
  while (bytes.size() >= 2) {
    const auto length = static_cast<std::size_t>((static_cast<unsigned>(bytes[0]) << 8U) |
                                                 static_cast<unsigned>(bytes[1]));
    if (length > bytes.size() - 2) return;
    handle(bytes.subspan(2, length));
    bytes = bytes.subspan(2 + length);
  }
}

volatile std::uint64_t g_sink = 0;

struct Totals {
  std::uint64_t ok = 0, malformed = 0, rejected = 0;
  std::size_t live_orders = 0;
};

double time_framing(const Stream& stream) {
  std::uint64_t sum = 0;
  const auto t0 = Clock::now();
  for_each_message(stream.bytes, [&](std::span<const std::byte> message) {
    sum += static_cast<std::uint64_t>(message[0]);
  });
  const auto t1 = Clock::now();
  g_sink = sum;
  return std::chrono::duration<double, std::nano>(t1 - t0).count();
}

template <bool kApply>
double time_parse(const Stream& stream, Totals& totals) {
  totals = {};
  book::OrderBook book;
  std::uint64_t sum = 0;
  const auto t0 = Clock::now();
  for_each_message(stream.bytes, [&](std::span<const std::byte> message) {
    feed::FeedEvent event;
    std::uint16_t locate = 0;
    const feed::ParseStatus status = feed::parse_itch_message(message, event, locate);
    sum += locate + event.index();
    if (status == feed::ParseStatus::Ok) {
      ++totals.ok;
      if constexpr (kApply) totals.rejected += feed::apply(event, book) ? 0U : 1U;
    } else if (status == feed::ParseStatus::Malformed) {
      ++totals.malformed;
    }
  });
  const auto t1 = Clock::now();
  g_sink = sum;
  totals.live_orders = book.order_count();
  return std::chrono::duration<double, std::nano>(t1 - t0).count();
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  if (!parse_args(argc, argv, opt)) {
    std::fprintf(stderr, "usage: bench_itch [--seed S] [--messages N] [--reps R] [--out FILE]\n");
    return 2;
  }
#ifndef NDEBUG
  std::fprintf(stderr, "warning: assertions are enabled; build with the release preset\n");
#endif

  const Stream stream = StreamBuilder{opt.seed, opt.messages}.take();

  constexpr std::size_t kPasses = 3;
  constexpr std::array<const char*, kPasses> kNames{"framing only", "parse",
                                                    "parse + apply to book"};
  std::array<std::vector<double>, kPasses> times;
  // One untimed round first, then R rounds of all three passes.
  for (int r = -1; r < opt.reps; ++r) {
    Totals parsed;
    Totals applied;
    const std::array<double, kPasses> round{time_framing(stream), time_parse<false>(stream, parsed),
                                            time_parse<true>(stream, applied)};
    if (parsed.ok != stream.book_events || parsed.malformed != 0 || applied.rejected != 0 ||
        applied.live_orders != stream.live_orders) {
      std::fprintf(stderr, "bench_itch: the parsed stream does not match the generated one\n");
      return 1;
    }
    for (std::size_t p = 0; p < kPasses && r >= 0; ++p) times[p].push_back(round[p]);
  }

  const auto messages = static_cast<double>(opt.messages);
  const auto bytes = static_cast<double>(stream.bytes.size());
  std::string report;
  appendf(report, "# ITCH 5.0 parser benchmark\n\n");
  appendf(report, "- commit: `%s`\n", bench::git_commit().c_str());
  appendf(report, "- machine: %s\n", bench::cpu_name().c_str());
  appendf(report, "- compiler: %s\n", bench::compiler_name().c_str());
  appendf(report,
          "- stream: synthetic, seed %" PRIu64 ", %" PRIu64
          " messages, %.1f MB, %.1f bytes per message with its length prefix\n",
          opt.seed, opt.messages, bytes / 1e6, bytes / messages);
  appendf(report, "- mix:");
  for (std::size_t t = 0; t < kTypes.size(); ++t) {
    appendf(report, "%s %c %.1f%%", t == 0 ? "" : ",", kTypes[t],
            100.0 * static_cast<double>(stream.counts[t]) / messages);
  }
  appendf(report,
          "\n- check: every pass parsed all %" PRIu64
          " book messages, none malformed, and the rebuilt book holds the expected %zu orders\n\n",
          stream.book_events, stream.live_orders);
  appendf(report, "Median of %d passes, single thread.\n\n", opt.reps);
  appendf(report, "| Pass | ns/message | M messages/s | GB/s | range (ns/message) |\n");
  appendf(report, "|---|---:|---:|---:|---:|\n");
  for (std::size_t p = 0; p < kPasses; ++p) {
    std::sort(times[p].begin(), times[p].end());
    const double median = times[p][times[p].size() / 2];
    appendf(report, "| %s | %.2f | %.1f | %.2f | %.2f-%.2f |\n", kNames[p], median / messages,
            1000.0 * messages / median, bytes / median, times[p].front() / messages,
            times[p].back() / messages);
  }

  std::fputs(report.c_str(), stdout);
  if (!opt.out.empty()) {
    FILE* f = std::fopen(opt.out.c_str(), "w");
    if (f == nullptr) {
      std::fprintf(stderr, "bench_itch: cannot write %s\n", opt.out.c_str());
      return 2;
    }
    std::fputs(report.c_str(), f);
    std::fclose(f);
  }
  return 0;
}
