#pragma once
// Random but reproducible command stream for differential testing.
//
// Reproducible means: the same seed gives the same commands on every platform and compiler.
// That rules out std::uniform_int_distribution (its output differs between libstdc++ and
// libc++), so we use our own tiny generator (splitmix64) and our own range mapping.

#include <cstdint>

#include "ledger.hpp"
#include "matching/commands.hpp"

namespace lob::testing {

/// splitmix64: tiny, fast, good enough for tests, identical everywhere.
class Rng {
 public:
  explicit Rng(std::uint64_t seed) : state_(seed) {}

  std::uint64_t next() {
    std::uint64_t z = (state_ += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
  }
  /// Uniform-ish in [0, n). The modulo bias is irrelevant for test data.
  std::uint64_t below(std::uint64_t n) { return next() % n; }
  /// true with probability percent / 100.
  bool chance(unsigned percent) { return below(100) < percent; }

 private:
  std::uint64_t state_;
};

struct FlowConfig {
  Price mid = 1000;            ///< prices cluster around this tick
  Price half_range = 8;        ///< prices stay within [mid - half_range, mid + half_range]
  unsigned passive_pct = 80;   ///< % of prices on the order's own side of mid (non-crossing)
  Qty max_qty = 40;            ///< typical order size 1..max_qty
  Qty max_big_qty = 400;       ///< occasional big order that sweeps several levels
  std::size_t min_live = 150;  ///< below this many resting orders, cancel less
  std::size_t max_live = 400;  ///< above this many resting orders, cancel more
};

class OrderFlow {
 public:
  explicit OrderFlow(std::uint64_t seed, FlowConfig config = {}) : rng_(seed), cfg_(config) {}

  /// Next command. Uses `ledger` to pick ids of orders that are (or were) live.
  matching::Command next(const Ledger& ledger);

 private:
  matching::Command new_order(const Ledger& ledger);
  matching::Command cancel(const Ledger& ledger);
  matching::Command modify(const Ledger& ledger);

  Price random_price(Side side);
  Qty random_qty();
  OrderId random_live_id(const Ledger& ledger);

  Rng rng_;
  FlowConfig cfg_;
  OrderId next_id_ = 1;
};

}  // namespace lob::testing
