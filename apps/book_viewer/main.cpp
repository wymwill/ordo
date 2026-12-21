// Prints the depth ladder of a book, either built by the matching engine from generated order
// flow or replayed from a LOBSTER day.
//
//   book_viewer [--levels L] --generate [--seed S] [--ops N]
//   book_viewer [--levels L] --lobster <message.csv> <orderbook.csv> [--rows N]
//
// --generate runs N random commands (limit, market and IOC orders, cancels, modifies around
// tick 1000; the same seed always gives the same book) through the engine. --lobster replays the
// first N rows of a LOBSTER day the way apps/replay does (default: the whole file).

#include <algorithm>
#include <charconv>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "book/order_book.hpp"
#include "feed/lobster.hpp"
#include "feed/lobster_book.hpp"
#include "matching/matching_engine.hpp"

namespace {

using lob::OrderId;
using lob::Price;
using lob::Side;
using lob::book::LevelView;
using lob::book::OrderBook;
namespace matching = lob::matching;

void print_ladder(const OrderBook& book, std::size_t levels) {
  std::vector<LevelView> bids(levels);
  std::vector<LevelView> asks(levels);
  bids.resize(book.depth(Side::Buy, bids));
  asks.resize(book.depth(Side::Sell, asks));

  std::printf("%8s %10s %12s | %-12s %10s %8s\n", "orders", "qty", "bid", "ask", "qty", "orders");
  for (std::size_t i = 0; i < levels && (i < bids.size() || i < asks.size()); ++i) {
    if (i < bids.size()) {
      std::printf("%8" PRIu32 " %10" PRIu64 " %12" PRId64, bids[i].order_count, bids[i].total_qty,
                  bids[i].price);
    } else {
      std::printf("%8s %10s %12s", "", "", "");
    }
    std::printf(" | ");
    if (i < asks.size()) {
      std::printf("%-12" PRId64 " %10" PRIu64 " %8" PRIu32, asks[i].price, asks[i].total_qty,
                  asks[i].order_count);
    }
    std::printf("\n");
  }
  const auto bid = book.best_price(Side::Buy);
  const auto ask = book.best_price(Side::Sell);
  if (bid && ask) {
    std::printf("spread %" PRId64 " ticks, mid %.1f\n", *ask - *bid,
                static_cast<double>(*ask + *bid) / 2.0);
  }
  std::printf("%zu resting orders\n", book.order_count());
}

// ---- generated flow -----------------------------------------------------------------------------

/// splitmix64: same sequence on every platform.
class Rng {
 public:
  explicit Rng(std::uint64_t seed) : state_(seed) {}
  std::uint64_t below(std::uint64_t n) {
    std::uint64_t z = (state_ += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (z ^ (z >> 31)) % n;
  }

 private:
  std::uint64_t state_;
};

struct CountingSink {
  std::uint64_t trades = 0;
  void on_event(const matching::Trade&) { ++trades; }
  template <class E>
  void on_event(const E&) {}
};

int generate(std::uint64_t seed, std::uint64_t ops, std::size_t levels) {
  CountingSink sink;
  matching::BasicMatchingEngine<CountingSink> engine(sink);
  Rng rng(seed);
  OrderId next_id = 1;
  for (std::uint64_t i = 0; i < ops; ++i) {
    const std::uint64_t roll = rng.below(100);
    // Cancels and modifies mostly target recent orders, which are more likely to be resting.
    const auto random_id = [&] {
      return next_id - 1 - rng.below(std::min<OrderId>(next_id - 1, 400));
    };
    if (roll < 50 || next_id == 1) {
      const Side side = rng.below(2) == 0 ? Side::Buy : Side::Sell;
      // Mostly passive prices on the order's own side of 1000, some crossing.
      const auto offset = static_cast<Price>(rng.below(12));
      const bool passive = rng.below(100) < 85;
      const Price price = (side == Side::Buy) == passive ? 1000 - offset : 1000 + offset;
      const std::uint64_t kind = rng.below(100);
      const matching::OrderType type = kind < 92   ? matching::OrderType::Limit
                                       : kind < 96 ? matching::OrderType::ImmediateOrCancel
                                                   : matching::OrderType::Market;
      engine.apply(matching::NewOrder{.id = next_id++,
                                      .client = static_cast<lob::ClientId>(rng.below(8)),
                                      .side = side,
                                      .type = type,
                                      .price = price,
                                      .qty = static_cast<lob::Qty>(1 + rng.below(50))});
    } else if (roll < 88) {
      engine.apply(matching::CancelOrder{.id = random_id()});
    } else {
      const OrderId id = random_id();
      if (const auto* order = engine.book().find(id)) {
        engine.apply(
            matching::ModifyOrder{.id = id,
                                  .new_price = order->price,
                                  .new_qty = static_cast<lob::Qty>(1 + rng.below(order->qty))});
      }
    }
  }
  std::printf("generated book: seed %" PRIu64 ", %" PRIu64 " commands, %" PRIu64 " trades\n\n",
              seed, ops, sink.trades);
  print_ladder(engine.book(), levels);
  return 0;
}

// ---- LOBSTER replay -----------------------------------------------------------------------------

using Snapshot = std::vector<lob::feed::SnapshotLevel>;

/// One orderbook row: AskPrice1,AskSize1,BidPrice1,BidSize1,AskPrice2,...
bool parse_row(std::string_view line, Snapshot& asks, Snapshot& bids) {
  std::vector<std::int64_t> fields;
  while (true) {
    const auto comma = line.find(',');
    const std::string_view field = line.substr(0, comma);
    std::int64_t value{};
    const auto [ptr, ec] = std::from_chars(field.data(), field.data() + field.size(), value);
    if (ec != std::errc{} || ptr != field.data() + field.size()) return false;
    fields.push_back(value);
    if (comma == std::string_view::npos) break;
    line.remove_prefix(comma + 1);
  }
  if (fields.empty() || fields.size() % 4 != 0) return false;
  asks.resize(fields.size() / 4);
  bids.resize(fields.size() / 4);
  for (std::size_t i = 0; i < asks.size(); ++i) {
    if (fields[4 * i + 1] < 0 || fields[4 * i + 3] < 0) return false;
    asks[i] = {fields[4 * i], static_cast<std::uint64_t>(fields[4 * i + 1])};
    bids[i] = {fields[4 * i + 2], static_cast<std::uint64_t>(fields[4 * i + 3])};
  }
  return true;
}

void strip_cr(std::string& line) {
  if (!line.empty() && line.back() == '\r') line.pop_back();
}

int replay(const char* message_path, const char* orderbook_path, std::uint64_t max_rows,
           std::size_t levels) {
  std::ifstream messages(message_path);
  std::ifstream books(orderbook_path);
  if (!messages || !books) {
    std::fprintf(stderr, "book_viewer: cannot open %s\n",
                 !messages ? message_path : orderbook_path);
    return 2;
  }
  lob::feed::LobsterBook lobster;
  Snapshot asks, bids, prev_asks, prev_bids;
  std::string msg_line, book_line;
  std::uint64_t rows = 0;
  std::uint64_t rejected = 0;
  while (rows < max_rows && std::getline(messages, msg_line) && std::getline(books, book_line)) {
    strip_cr(msg_line);
    strip_cr(book_line);
    if (!parse_row(book_line, asks, bids)) {
      std::fprintf(stderr, "book_viewer: orderbook row %" PRIu64 " is not valid\n", rows + 1);
      return 2;
    }
    lob::feed::FeedEvent event;
    const bool ok = lob::feed::parse_lobster_line(msg_line, event) == lob::feed::ParseStatus::Ok;
    if (++rows == 1) {
      if (!lobster.start(asks, bids, ok ? &event : nullptr)) ++rejected;
    } else {
      if (ok && !lobster.apply(event)) ++rejected;
      lobster.sync_revealed(prev_asks, prev_bids, asks, bids);
    }
    prev_asks = asks;
    prev_bids = bids;
  }
  std::printf("LOBSTER replay: %" PRIu64 " messages, %" PRIu64 " rejected\n\n", rows, rejected);
  print_ladder(lobster.book(), levels);
  return 0;
}

void usage(const char* argv0) {
  std::fprintf(stderr,
               "usage: %s [--levels L] --generate [--seed S] [--ops N]\n"
               "       %s [--levels L] --lobster <message.csv> <orderbook.csv> [--rows N]\n",
               argv0, argv0);
}

}  // namespace

int main(int argc, char** argv) {
  enum class Mode { None, Generate, Lobster } mode = Mode::None;
  std::size_t levels = 10;
  std::uint64_t seed = 1;
  std::uint64_t ops = 100'000;
  std::uint64_t rows = UINT64_MAX;
  const char* message_path = nullptr;
  const char* orderbook_path = nullptr;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool has_value = i + 1 < argc;
    if (arg == "--generate") {
      mode = Mode::Generate;
    } else if (arg == "--lobster" && i + 2 < argc) {
      mode = Mode::Lobster;
      message_path = argv[++i];
      orderbook_path = argv[++i];
    } else if (arg == "--levels" && has_value) {
      levels = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--seed" && has_value) {
      seed = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--ops" && has_value) {
      ops = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--rows" && has_value) {
      rows = std::strtoull(argv[++i], nullptr, 10);
    } else {
      usage(argv[0]);
      return 2;
    }
  }
  if (levels == 0) levels = 1;
  switch (mode) {
    case Mode::Generate:
      return generate(seed, ops, levels);
    case Mode::Lobster:
      return replay(message_path, orderbook_path, rows, levels);
    case Mode::None:
      break;
  }
  usage(argv[0]);
  return 2;
}
