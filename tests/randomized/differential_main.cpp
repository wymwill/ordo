// Differential test: the same random commands go into MatchingEngine and ReferenceEngine.
// After EVERY command:
//   1. both must emit identical event sequences
//   2. both must show identical depth on both sides
//   3. the event ledger must agree with the engine (conservation, legality, public invariants)
//   4. OrderBook::check_invariants() must hold
// Any failure prints the seed, the command index and a one-line reproduction command.
//
//   test_differential [--seed S] [--seeds K] [--ops N] [--regressions FILE]
//
// Runs seeds S, S+1, ..., S+K-1 with N commands each, then every line of FILE
// ("<seed> <ops>", '#' starts a comment). Exit code 0 only if everything passed.

#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "ledger.hpp"
#include "matching/matching_engine.hpp"
#include "order_flow.hpp"
#include "printing.hpp"
#include "reference_engine.hpp"

namespace {

using namespace lob;
using namespace lob::matching;
using lob::testing::describe;

struct Options {
  std::uint64_t seed = 1;
  std::uint64_t seeds = 1;
  std::uint64_t ops = 100'000;
  std::string regressions;
};

bool parse_u64(std::string_view text, std::uint64_t& out) {
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
  return ec == std::errc{} && ptr == text.data() + text.size();
}

bool parse_args(int argc, char** argv, Options& opt) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool has_value = i + 1 < argc;
    if (arg == "--seed" && has_value && parse_u64(argv[i + 1], opt.seed)) {
      ++i;
    } else if (arg == "--seeds" && has_value && parse_u64(argv[i + 1], opt.seeds)) {
      ++i;
    } else if (arg == "--ops" && has_value && parse_u64(argv[i + 1], opt.ops)) {
      ++i;
    } else if (arg == "--regressions" && has_value) {
      opt.regressions = argv[++i];
    } else {
      std::cerr << "usage: test_differential [--seed S] [--seeds K] [--ops N] "
                   "[--regressions FILE]\n";
      return false;
    }
  }
  return true;
}

std::vector<book::LevelView> full_depth(std::size_t order_count, Side side, const auto& source) {
  std::vector<book::LevelView> levels(order_count + 1);
  levels.resize(std::min(source.depth(side, levels), levels.size()));
  return levels;
}

// Runs one seed. Returns true if every check passed.
bool run(std::uint64_t seed, std::uint64_t ops) {
  RecordingSink engine_events;
  RecordingSink reference_events;
  MatchingEngine engine{engine_events};
  testing::ReferenceEngine reference{reference_events};
  testing::Ledger ledger;
  testing::OrderFlow flow{seed};
  std::uint64_t live_sum = 0;

  for (std::uint64_t i = 0; i < ops; ++i) {
    const Command command = flow.next(ledger);
    engine_events.events.clear();
    reference_events.events.clear();
    engine.apply(command);
    reference.apply(command);

    std::string error;
    if (engine_events.events != reference_events.events) {
      error = "events differ.\nengine:\n" + describe(engine_events.events) + "reference:\n" +
              describe(reference_events.events);
    }
    if (error.empty()) {
      for (const Side side : {Side::Buy, Side::Sell}) {
        const auto mine = full_depth(engine.book().order_count(), side, engine.book());
        const auto ref = full_depth(reference.order_count(), side, reference);
        if (mine != ref) {
          std::ostringstream os;
          os << side << " depth differs.\nengine:\n"
             << describe(mine) << "reference:\n"
             << describe(ref);
          error = os.str();
          break;
        }
      }
    }
    if (error.empty()) error = ledger.check(command, engine_events.events, engine.book());
    if (error.empty() && !engine.book().check_invariants()) {
      error = "OrderBook::check_invariants() returned false";
    }

    live_sum += ledger.live_count();
    if (!error.empty()) {
      std::cerr << "\nFAIL seed=" << seed << " command #" << i << ": " << command << '\n'
                << error << "\nreproduce: test_differential --seed " << seed << " --ops " << i + 1
                << "\nthen add \"" << seed << ' ' << i + 1
                << "\" to tests/randomized/regression_seeds.txt\n";
      return false;
    }
  }

  const auto& s = ledger.stats();
  std::cout << "seed " << seed << ": " << ops << " commands, " << s.accepted << " accepted, "
            << s.rejected << " rejected, " << s.trades << " trades (" << s.traded_qty << " qty), "
            << s.rested << " rested, " << s.modifies << " modifies, " << s.cancelled_qty
            << " qty cancelled, " << (ops ? live_sum / ops : 0) << " resting on average\n";

  // A run where nothing traded proves nothing (e.g. both engines are still stubs).
  if (ops >= 1000 && (s.trades == 0 || s.rested == 0 || s.modifies == 0)) {
    std::cerr << "FAIL seed=" << seed
              << ": the run had no trades, resting orders or modifies, "
                 "so it tested nothing\n";
    return false;
  }
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  if (!parse_args(argc, argv, opt)) return 2;

  bool ok = true;
  for (std::uint64_t k = 0; k < opt.seeds; ++k) ok = run(opt.seed + k, opt.ops) && ok;

  if (!opt.regressions.empty()) {
    std::ifstream file(opt.regressions);
    if (!file) {
      std::cerr << "cannot open " << opt.regressions << '\n';
      return 2;
    }
    std::string line;
    while (std::getline(file, line)) {
      line = line.substr(0, line.find('#'));
      std::istringstream fields(line);
      std::uint64_t seed = 0;
      std::uint64_t ops = 0;
      if (fields >> seed >> ops) ok = run(seed, ops) && ok;
    }
  }

  std::cout << (ok ? "PASS\n" : "FAIL\n");
  return ok ? 0 : 1;
}
