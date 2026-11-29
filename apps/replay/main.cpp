// Replays a LOBSTER message file into an OrderBook and compares the book with LOBSTER's
// orderbook file after every message.
//
//   replay <message.csv> <orderbook.csv> [--keep-going] [--report N]
//
// Exit code: 0 = every row matched, 1 = mismatch, 2 = usage or I/O error.

#include <charconv>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "book/order_book.hpp"
#include "feed/feed_event.hpp"
#include "feed/lobster.hpp"
#include "feed/lobster_book.hpp"

namespace {

using lob::Price;
using lob::Side;
using lob::book::LevelView;
using lob::book::OrderBook;

/// One level of one side as LOBSTER prints it. size == 0 means "no level here".
using GoldenLevel = lob::feed::SnapshotLevel;

/// One orderbook row: AskPrice1,AskSize1,BidPrice1,BidSize1,AskPrice2,...
struct GoldenRow {
  std::vector<GoldenLevel> asks;
  std::vector<GoldenLevel> bids;
};

void strip_cr(std::string& line) {
  if (!line.empty() && line.back() == '\r') line.pop_back();
}

bool parse_golden_row(std::string_view line, GoldenRow& row) {
  std::vector<std::int64_t> fields;
  fields.reserve(40);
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
  const std::size_t levels = fields.size() / 4;
  row.asks.resize(levels);
  row.bids.resize(levels);
  for (std::size_t i = 0; i < levels; ++i) {
    if (fields[4 * i + 1] < 0 || fields[4 * i + 3] < 0) return false;
    row.asks[i] = {fields[4 * i], static_cast<std::uint64_t>(fields[4 * i + 1])};
    row.bids[i] = {fields[4 * i + 2], static_cast<std::uint64_t>(fields[4 * i + 3])};
  }
  return true;
}

bool level_matches(const GoldenLevel& want, const std::vector<LevelView>& ours, std::size_t n,
                   std::size_t i) {
  if (want.size == 0) return i >= n;
  return i < n && ours[i].price == want.price && ours[i].total_qty == want.size;
}

void print_cell(const std::vector<LevelView>& ours, std::size_t n, std::size_t i) {
  if (i < n) {
    std::printf(" %12" PRId64 " x %-8" PRIu64, ours[i].price, ours[i].total_qty);
  } else {
    std::printf(" %12s   %-8s", "-", "");
  }
}

void print_golden_cell(const GoldenLevel& g) {
  if (g.size == 0) {
    std::printf(" %12s   %-8s", "-", "");
  } else {
    std::printf(" %12" PRId64 " x %-8" PRIu64, g.price, g.size);
  }
}

void print_books(const GoldenRow& want, const std::vector<LevelView>& asks, std::size_t n_asks,
                 const std::vector<LevelView>& bids, std::size_t n_bids) {
  std::printf("   lvl |%-24s|%-24s||%-24s|%-24s\n", " our ask", " LOBSTER ask", " our bid",
              " LOBSTER bid");
  for (std::size_t i = 0; i < want.asks.size(); ++i) {
    const bool ok_ask = level_matches(want.asks[i], asks, n_asks, i);
    const bool ok_bid = level_matches(want.bids[i], bids, n_bids, i);
    std::printf("%s %3zu |", (ok_ask && ok_bid) ? "  " : "!!", i + 1);
    print_cell(asks, n_asks, i);
    std::printf("|");
    print_golden_cell(want.asks[i]);
    std::printf("||");
    print_cell(bids, n_bids, i);
    std::printf("|");
    print_golden_cell(want.bids[i]);
    std::printf("\n");
  }
}

struct Options {
  const char* message_path = nullptr;
  const char* orderbook_path = nullptr;
  bool keep_going = false;
  long report = 10;
};

bool parse_args(int argc, char** argv, Options& opt) {
  int positional = 0;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--keep-going") {
      opt.keep_going = true;
    } else if (arg == "--report" && i + 1 < argc) {
      opt.report = std::strtol(argv[++i], nullptr, 10);
    } else if (!arg.empty() && arg[0] != '-' && positional < 2) {
      (positional++ == 0 ? opt.message_path : opt.orderbook_path) = argv[i];
    } else {
      return false;
    }
  }
  return positional == 2;
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  if (!parse_args(argc, argv, opt)) {
    std::fprintf(stderr, "usage: %s <message.csv> <orderbook.csv> [--keep-going] [--report N]\n",
                 argv[0]);
    return 2;
  }
  std::ifstream messages(opt.message_path);
  std::ifstream books(opt.orderbook_path);
  if (!messages || !books) {
    std::fprintf(stderr, "replay: cannot open %s\n",
                 !messages ? opt.message_path : opt.orderbook_path);
    return 2;
  }

  lob::feed::LobsterBook lobster;
  const OrderBook& book = lobster.book();
  GoldenRow want;
  GoldenRow prev;
  std::vector<LevelView> asks;
  std::vector<LevelView> bids;
  std::string msg_line;
  std::string book_line;

  std::uint64_t rows = 0;
  std::uint64_t matched = 0;
  std::uint64_t ignored = 0;
  std::uint64_t malformed = 0;
  std::uint64_t rejected = 0;
  std::uint64_t mismatched = 0;
  bool length_mismatch = false;

  const auto start = std::chrono::steady_clock::now();
  while (true) {
    const bool have_msg = static_cast<bool>(std::getline(messages, msg_line));
    const bool have_book = static_cast<bool>(std::getline(books, book_line));
    if (!have_msg && !have_book) break;
    if (have_msg != have_book) {
      length_mismatch = true;
      break;
    }
    ++rows;
    strip_cr(msg_line);
    strip_cr(book_line);

    if (!parse_golden_row(book_line, want)) {
      std::fprintf(stderr, "replay: orderbook row %" PRIu64 " is not valid: %s\n", rows,
                   book_line.c_str());
      return 2;
    }

    const char* reason = nullptr;
    lob::feed::FeedEvent event;
    const lob::feed::ParseStatus status = lob::feed::parse_lobster_line(msg_line, event);
    if (rows == 1) {
      // Seed the orders that predate the file from row 1 (see lobster_book.hpp).
      const bool ok = status == lob::feed::ParseStatus::Ok;
      if (!lobster.start(want.asks, want.bids, ok ? &event : nullptr)) {
        ++rejected;
        reason = "could not seed the starting book from row 1";
      }
    }
    switch (rows == 1 && status == lob::feed::ParseStatus::Ok ? lob::feed::ParseStatus::Ignored
                                                              : status) {
      case lob::feed::ParseStatus::Ok:
        if (!lobster.apply(event)) {
          ++rejected;
          reason = "apply() rejected the message";
        }
        break;
      case lob::feed::ParseStatus::Ignored:
        if (status == lob::feed::ParseStatus::Ignored) ++ignored;
        break;
      case lob::feed::ParseStatus::Malformed:
        ++malformed;
        reason = "parse_lobster_line() says malformed";
        break;
    }

    if (rows > 1) lobster.sync_revealed(prev.asks, prev.bids, want.asks, want.bids);
    prev = want;

    asks.resize(want.asks.size());
    bids.resize(want.bids.size());
    const std::size_t n_asks = book.depth(Side::Sell, asks);
    const std::size_t n_bids = book.depth(Side::Buy, bids);

    bool same = true;
    for (std::size_t i = 0; i < want.asks.size(); ++i) {
      same = same && level_matches(want.asks[i], asks, n_asks, i) &&
             level_matches(want.bids[i], bids, n_bids, i);
    }
    if (same && reason == nullptr) {
      ++matched;
      continue;
    }

    ++mismatched;
    if (!opt.keep_going || static_cast<long>(mismatched) <= opt.report) {
      std::printf("MISMATCH at message %" PRIu64 ": %s\n", rows, msg_line.c_str());
      if (reason != nullptr) std::printf("  reason: %s\n", reason);
      if (!same) print_books(want, asks, n_asks, bids, n_bids);
      std::printf("\n");
    }
    if (!opt.keep_going) break;
  }
  const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);

  if (length_mismatch) {
    std::printf("ERROR: the two files have different numbers of rows (stopped at row %" PRIu64
                ")\n",
                rows + 1);
  }
  const double pct =
      rows == 0 ? 0.0 : 100.0 * static_cast<double>(matched) / static_cast<double>(rows);
  std::printf("rows %" PRIu64 "  matched %" PRIu64 " (%.4f%%)  mismatched %" PRIu64
              "  ignored %" PRIu64 "  malformed %" PRIu64 "  rejected %" PRIu64
              "  levels %zu  %.2fs%s\n",
              rows, matched, pct, mismatched, ignored, malformed, rejected, want.asks.size(),
              elapsed.count(), opt.keep_going ? "" : (mismatched ? "  (stopped early)" : ""));
  std::printf("unseen orders: %" PRIu64 " messages matched to seeded or revealed levels, %" PRIu64
              " untracked; levels revealed from beyond the window: %" PRIu64 "\n",
              lobster.placeholder_hits(), lobster.untracked(), lobster.revealed_levels());
  return (mismatched == 0 && !length_mismatch && rows > 0) ? 0 : 1;
}
