// Latency and throughput benchmark for MatchingEngine on synthetic order flow.
//
//   bench [--seed S] [--warmup W] [--ops N] [--reps R] [--virtual-sink] [--out FILE]
//
// Commands are generated up front (order_flow + ledger) so generation is never timed. Every
// run replays the same commands into a fresh engine:
//   1. latency: W warm-up commands untimed, then N commands each timed on its own
//   2. throughput: the same W + N commands, the N timed as one batch, repeated R times
//   3. risk: the flow's new orders through RiskChecker alone, timed as one batch, repeated R times
// Per-command times include the cost of reading the clock; it is measured and reported, not
// subtracted. This measures service time of a single-threaded engine called in a loop, so
// there is no queueing and no coordinated omission to correct for.
//
// The engine sends events to a concrete sink type, so each event is a direct call. With
// --virtual-sink it goes through the EventSink interface instead (one virtual call and one Event
// variant per event), which isolates the cost of that indirection.

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "environment.hpp"
#include "ledger.hpp"
#include "matching/matching_engine.hpp"
#include "order_flow.hpp"
#include "risk/risk_checker.hpp"

// ---- allocation counter ----------------------------------------------------------------------
// Replaces global new/delete in this binary only. A plain counter: the benchmark is
// single-threaded.

namespace {
std::uint64_t g_allocations = 0;
}  // namespace

void* operator new(std::size_t size) {
  ++g_allocations;
  if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
  ++g_allocations;
  if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t size, std::align_val_t align) {
  ++g_allocations;
  const auto a = static_cast<std::size_t>(align);
  if (void* p = std::aligned_alloc(a, (size + a - 1) / a * a)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t size, std::align_val_t align) { return operator new(size, align); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

namespace {

using namespace lob;
using namespace lob::matching;
using Clock = std::chrono::steady_clock;
using bench::appendf;

// ---- options -----------------------------------------------------------------------------------

struct Options {
  std::uint64_t seed = 1;
  std::uint64_t warmup = 200'000;
  std::uint64_t ops = 1'000'000;
  int reps = 5;
  bool virtual_sink = false;
  std::string out;
};

bool parse_args(int argc, char** argv, Options& opt) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool has_value = i + 1 < argc;
    if (arg == "--seed" && has_value) {
      opt.seed = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--warmup" && has_value) {
      opt.warmup = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--ops" && has_value) {
      opt.ops = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--reps" && has_value) {
      opt.reps = std::atoi(argv[++i]);
    } else if (arg == "--virtual-sink") {
      opt.virtual_sink = true;
    } else if (arg == "--out" && has_value) {
      opt.out = argv[++i];
    } else {
      return false;
    }
  }
  return opt.ops > 0 && opt.reps > 0;
}

// ---- command generation ----------------------------------------------------------------------

std::vector<Command> generate(std::uint64_t seed, std::uint64_t count) {
  std::vector<Command> commands;
  commands.reserve(count);
  RecordingSink sink;
  MatchingEngine engine{sink};
  testing::Ledger ledger;
  testing::OrderFlow flow{seed};
  for (std::uint64_t i = 0; i < count; ++i) {
    const Command command = flow.next(ledger);
    sink.events.clear();
    engine.apply(command);
    (void)ledger.check(command, sink.events, engine.book());  // keeps the live-id set current
    commands.push_back(command);
  }
  return commands;
}

// ---- outcome classification --------------------------------------------------------------------

enum Category : std::size_t { kNewRests, kNewTrades, kCancel, kModify, kRejected, kCount };
constexpr const char* kCategoryNames[kCount] = {"new order, rests", "new order, trades", "cancel",
                                                "modify", "rejected"};

/// Cheapest useful sink: counts events and remembers what this command did. Takes each event
/// type directly, so the engine never builds an Event variant for it.
class ProbeSink {
 public:
  template <class E>
  void on_event(const E&) {
    ++events;
    if constexpr (std::is_same_v<E, Trade>) traded = true;
    if constexpr (std::is_same_v<E, OrderRejected>) rejected = true;
  }
  void reset() { traded = rejected = false; }
  std::uint64_t events = 0;
  bool traded = false;
  bool rejected = false;
};

/// The same probe behind the virtual EventSink interface.
class VirtualProbeSink final : public EventSink {
 public:
  void on_event(const Event& event) override {
    std::visit([this](const auto& e) { probe.on_event(e); }, event);
  }
  ProbeSink probe;
};

/// Engine and sink for one run, direct or virtual.
template <bool Virtual>
struct Harness {
  using SinkType = std::conditional_t<Virtual, VirtualProbeSink, ProbeSink>;
  SinkType sink;
  BasicMatchingEngine<std::conditional_t<Virtual, EventSink, ProbeSink>> engine{sink};
  ProbeSink& probe() {
    if constexpr (Virtual) {
      return sink.probe;
    } else {
      return sink;
    }
  }
};

Category classify(const Command& command, const ProbeSink& sink) {
  if (sink.rejected) return kRejected;
  if (std::holds_alternative<CancelOrder>(command)) return kCancel;
  if (std::holds_alternative<ModifyOrder>(command)) return kModify;
  return sink.traded ? kNewTrades : kNewRests;
}

// ---- statistics --------------------------------------------------------------------------------

struct Summary {
  std::size_t count = 0;
  std::uint64_t p50 = 0, p90 = 0, p99 = 0, p999 = 0, max = 0;
  double mean = 0.0;
  double allocs_per_op = 0.0;
};

std::uint64_t nearest_rank(const std::vector<std::uint32_t>& sorted, double q) {
  if (sorted.empty()) return 0;
  auto rank = static_cast<std::size_t>(q * static_cast<double>(sorted.size()) + 0.999999);
  rank = std::clamp<std::size_t>(rank, 1, sorted.size());
  return sorted[rank - 1];
}

Summary summarize(std::vector<std::uint32_t>& samples, std::uint64_t allocations) {
  Summary s;
  s.count = samples.size();
  if (samples.empty()) return s;
  std::sort(samples.begin(), samples.end());
  double sum = 0;
  for (const auto v : samples) sum += v;
  s.mean = sum / static_cast<double>(samples.size());
  s.p50 = nearest_rank(samples, 0.50);
  s.p90 = nearest_rank(samples, 0.90);
  s.p99 = nearest_rank(samples, 0.99);
  s.p999 = nearest_rank(samples, 0.999);
  s.max = samples.back();
  s.allocs_per_op = static_cast<double>(allocations) / static_cast<double>(samples.size());
  return s;
}

std::uint32_t to_ns(Clock::duration d) {
  const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();
  return static_cast<std::uint32_t>(std::clamp<long long>(ns, 0, UINT32_MAX));
}

struct Measurements {
  std::vector<std::uint32_t> samples[kCount + 1];
  std::uint64_t allocations[kCount + 1] = {};
  std::vector<double> ns_per_op;
  std::uint64_t checksum = 0;
};

template <bool Virtual>
void measure(const Options& opt, const std::vector<Command>& commands, Measurements& m) {
  // 1. Latency: one sample per measured command, bucketed by what the command did.
  for (auto& s : m.samples) s.reserve(opt.ops);
  {
    Harness<Virtual> h;
    ProbeSink& probe = h.probe();
    for (std::uint64_t i = 0; i < opt.warmup; ++i) h.engine.apply(commands[i]);
    for (std::uint64_t i = opt.warmup; i < commands.size(); ++i) {
      probe.reset();
      const std::uint64_t allocs_before = g_allocations;
      const auto t0 = Clock::now();
      h.engine.apply(commands[i]);
      const auto t1 = Clock::now();
      const std::uint64_t allocs = g_allocations - allocs_before;
      const std::uint32_t ns = to_ns(t1 - t0);
      const Category c = classify(commands[i], probe);
      m.samples[c].push_back(ns);
      m.allocations[c] += allocs;
      m.samples[kCount].push_back(ns);
      m.allocations[kCount] += allocs;
    }
    m.checksum += probe.events + h.engine.book().order_count();
  }

  // 2. Throughput: the measured commands as one timed batch, fresh engine each repetition.
  for (int r = 0; r < opt.reps; ++r) {
    Harness<Virtual> h;
    for (std::uint64_t i = 0; i < opt.warmup; ++i) h.engine.apply(commands[i]);
    const auto t0 = Clock::now();
    for (std::uint64_t i = opt.warmup; i < commands.size(); ++i) h.engine.apply(commands[i]);
    const auto t1 = Clock::now();
    m.ns_per_op.push_back(std::chrono::duration<double, std::nano>(t1 - t0).count() /
                          static_cast<double>(opt.ops));
    m.checksum += h.probe().events;
  }
}

// ---- risk checks
// ---------------------------------------------------------------------------------

/// One new order as the risk checker sees it, with what it traded on arrival.
struct RiskInput {
  NewOrder order;
  std::optional<Price> reference_price;  ///< last trade price before the order
  Qty filled = 0;
};

struct TradeProbe {
  template <class E>
  void on_event(const E& event) {
    if constexpr (std::is_same_v<E, Trade>) {
      filled += event.qty;
      last_price = event.price;
    }
  }
  Qty filled = 0;
  std::optional<Price> last_price;
};

/// The new orders of `commands`, spread over `clients` client ids.
std::vector<RiskInput> risk_inputs(const std::vector<Command>& commands, std::uint32_t clients) {
  std::vector<RiskInput> inputs;
  TradeProbe probe;
  BasicMatchingEngine<TradeProbe> engine{probe};
  testing::Rng rng{1};
  for (const Command& command : commands) {
    RiskInput input;
    input.reference_price = probe.last_price;
    probe.filled = 0;
    engine.apply(command);
    if (const auto* order = std::get_if<NewOrder>(&command)) {
      input.order = *order;
      input.order.client = static_cast<ClientId>(1 + rng.below(clients));
      input.filled = probe.filled;
      inputs.push_back(input);
    }
  }
  return inputs;
}

struct RiskResult {
  std::uint32_t clients = 0;
  std::size_t orders = 0;
  double accepted_pct = 0;
  double check_ns = 0;       ///< check() per order
  double with_fills_ns = 0;  ///< check(), plus on_fill() for orders that traded, per order
  std::uint64_t allocations = 0;
};

RiskResult measure_risk(const Options& opt, const std::vector<Command>& commands,
                        std::uint32_t clients) {
  // Limits the flow stays inside, apart from its invalid prices: an accepted order runs all rules.
  const risk::RiskLimits limits{
      .max_order_qty = 1'000, .max_abs_position = 1'000'000'000, .price_band_ticks = 100};
  const std::vector<RiskInput> inputs = risk_inputs(commands, clients);
  RiskResult result{.clients = clients, .orders = inputs.size()};
  if (inputs.empty()) return result;
  const auto per_order = [&](Clock::duration d) {
    return std::chrono::duration<double, std::nano>(d).count() / static_cast<double>(inputs.size());
  };
  std::vector<double> check_ns;
  std::vector<double> with_fills_ns;
  std::uint64_t accepted = 0;
  for (int r = 0; r < opt.reps; ++r) {
    risk::RiskChecker checker{limits};
    for (std::uint32_t c = 1; c <= clients; ++c) checker.on_fill(c, Side::Buy, 1);
    const std::uint64_t allocs_before = g_allocations;
    accepted = 0;
    const auto t0 = Clock::now();
    for (const RiskInput& in : inputs) {
      accepted += checker.check(in.order, in.reference_price) == risk::RiskVerdict::Accept;
    }
    const auto t1 = Clock::now();
    std::uint64_t accepted_again = 0;
    for (const RiskInput& in : inputs) {
      accepted_again += checker.check(in.order, in.reference_price) == risk::RiskVerdict::Accept;
      if (in.filled > 0) checker.on_fill(in.order.client, in.order.side, in.filled);
    }
    const auto t2 = Clock::now();
    result.allocations += g_allocations - allocs_before;
    if (accepted != accepted_again) {
      std::fprintf(stderr, "bench: risk verdicts differ between passes\n");
      std::exit(1);
    }
    check_ns.push_back(per_order(t1 - t0));
    with_fills_ns.push_back(per_order(t2 - t1));
  }
  std::sort(check_ns.begin(), check_ns.end());
  std::sort(with_fills_ns.begin(), with_fills_ns.end());
  result.check_ns = check_ns[check_ns.size() / 2];
  result.with_fills_ns = with_fills_ns[with_fills_ns.size() / 2];
  result.accepted_pct = 100.0 * static_cast<double>(accepted) / static_cast<double>(inputs.size());
  return result;
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  if (!parse_args(argc, argv, opt)) {
    std::fprintf(stderr,
                 "usage: bench [--seed S] [--warmup W] [--ops N] [--reps R] [--virtual-sink] "
                 "[--out FILE]\n");
    return 2;
  }
#ifndef NDEBUG
  std::fprintf(stderr, "warning: assertions are enabled; build with the release preset\n");
#endif

  const std::vector<Command> commands = generate(opt.seed, opt.warmup + opt.ops);
  const bench::ClockInfo clock = bench::measure_clock();

  Measurements m;
  if (opt.virtual_sink) {
    measure<true>(opt, commands, m);
  } else {
    measure<false>(opt, commands, m);
  }
  std::sort(m.ns_per_op.begin(), m.ns_per_op.end());
  const double median_ns = m.ns_per_op[m.ns_per_op.size() / 2];

  // Report.
  std::string report;
  appendf(report, "# Ordo benchmark\n\n");
  appendf(report, "- commit: `%s`\n", bench::git_commit().c_str());
  appendf(report, "- machine: %s\n", bench::cpu_name().c_str());
  appendf(report, "- compiler: %s\n", bench::compiler_name().c_str());
  appendf(report, "- flow: seed %" PRIu64 ", %" PRIu64 " warm-up + %" PRIu64 " measured commands\n",
          opt.seed, opt.warmup, opt.ops);
  appendf(report, "- sink: %s\n",
          opt.virtual_sink ? "virtual (EventSink, one Event variant per event)"
                           : "direct (concrete sink type, inlined)");
  appendf(report,
          "- clock: steady_clock, resolution %.1f ns, %.1f ns per read. Per-command samples "
          "are multiples of the resolution and include one read; the batch throughput below "
          "is not affected\n\n",
          clock.resolution_ns, clock.read_cost_ns);

  appendf(report, "## Latency per command (ns)\n\n");
  appendf(report, "| Command | Count | p50 | p90 | p99 | p99.9 | max | allocs/op |\n");
  appendf(report, "|---|---:|---:|---:|---:|---:|---:|---:|\n");
  for (std::size_t c = 0; c <= kCount; ++c) {
    const Summary s = summarize(m.samples[c], m.allocations[c]);
    appendf(report,
            "| %s | %zu | %" PRIu64 " | %" PRIu64 " | %" PRIu64 " | %" PRIu64 " | %" PRIu64
            " | %.2f |\n",
            c == kCount ? "**all**" : kCategoryNames[c], s.count, s.p50, s.p90, s.p99, s.p999,
            s.max, s.allocs_per_op);
  }
  appendf(report, "\n## Throughput\n\n");
  appendf(report, "- median of %d batches: **%.1f ns per command, %.2fM commands/s**\n", opt.reps,
          median_ns, 1000.0 / median_ns);
  appendf(report, "- fastest %.1f ns, slowest %.1f ns per command\n", m.ns_per_op.front(),
          m.ns_per_op.back());
  appendf(report, "\nchecksum %" PRIu64 "\n", m.checksum);

  appendf(report, "\n## Pre-trade risk check (ns per order)\n\n");
  appendf(report,
          "RiskChecker alone, on the new orders of the same flow, one timed batch, median of %d. "
          "The engine timings above do not include it.\n\n",
          opt.reps);
  appendf(report, "| Clients | Orders | Accepted | check | check + on_fill | allocs |\n");
  appendf(report, "|---:|---:|---:|---:|---:|---:|\n");
  for (const std::uint32_t clients : {4U, 1000U}) {
    const RiskResult r = measure_risk(opt, commands, clients);
    appendf(report, "| %u | %zu | %.1f%% | %.2f | %.2f | %" PRIu64 " |\n", r.clients, r.orders,
            r.accepted_pct, r.check_ns, r.with_fills_ns, r.allocations);
  }

  std::fputs(report.c_str(), stdout);
  if (!opt.out.empty()) {
    FILE* f = std::fopen(opt.out.c_str(), "w");
    if (f == nullptr) {
      std::fprintf(stderr, "bench: cannot write %s\n", opt.out.c_str());
      return 2;
    }
    std::fputs(report.c_str(), f);
    std::fclose(f);
  }
  return 0;
}
