// Latency and throughput benchmark for MatchingEngine on synthetic order flow.
//
//   bench [--seed S] [--warmup W] [--ops N] [--reps R] [--virtual-sink] [--out FILE]
//
// Commands are generated up front (order_flow + ledger) so generation is never timed. Every
// run replays the same commands into a fresh engine:
//   1. latency: W warm-up commands untimed, then N commands each timed on its own
//   2. throughput: the same W + N commands, the N timed as one batch, repeated R times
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
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif

#include "ledger.hpp"
#include "matching/matching_engine.hpp"
#include "order_flow.hpp"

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

// ---- clock characterization --------------------------------------------------------------------

struct ClockInfo {
  double resolution_ns = 0;  ///< smallest non-zero step between two reads
  double read_cost_ns = 0;   ///< mean cost of one Clock::now(), from a batch of reads
};

volatile std::int64_t g_clock_sink = 0;

ClockInfo measure_clock() {
  ClockInfo info;
  // Smallest non-zero step between consecutive reads, averaged over many steps so a tick that
  // is not a whole number of nanoseconds (24 MHz = 41.67 ns) is reported exactly.
  constexpr int kSteps = 100'000;
  const auto first = Clock::now();
  auto last = first;
  for (int i = 0; i < kSteps; ++i) {
    auto next = Clock::now();
    while (next == last) next = Clock::now();
    last = next;
  }
  const double span = std::chrono::duration<double, std::nano>(last - first).count();
  info.resolution_ns = span / kSteps;

  constexpr int kReads = 10'000'000;
  std::int64_t acc = 0;
  const auto start = Clock::now();
  for (int i = 0; i < kReads; ++i) acc += Clock::now().time_since_epoch().count();
  const auto stop = Clock::now();
  g_clock_sink = acc;
  info.read_cost_ns = std::chrono::duration<double, std::nano>(stop - start).count() / kReads;
  return info;
}

// ---- environment -------------------------------------------------------------------------------

std::string cpu_name() {
#if defined(__APPLE__)
  char buf[256] = {};
  std::size_t len = sizeof(buf);
  if (sysctlbyname("machdep.cpu.brand_string", buf, &len, nullptr, 0) == 0) return buf;
#else
  if (FILE* f = std::fopen("/proc/cpuinfo", "r")) {
    char line[512];
    while (std::fgets(line, sizeof(line), f)) {
      if (std::strncmp(line, "model name", 10) == 0) {
        std::fclose(f);
        std::string s = line;
        const auto colon = s.find(':');
        s = colon == std::string::npos ? s : s.substr(colon + 2);
        if (!s.empty() && s.back() == '\n') s.pop_back();
        return s;
      }
    }
    std::fclose(f);
  }
#endif
  return "unknown CPU";
}

std::string compiler_name() {
#if defined(__clang__)
  return std::string("clang ") + __clang_version__;
#elif defined(__GNUC__)
  return std::string("GCC ") + __VERSION__;
#else
  return "unknown compiler";
#endif
}

__attribute__((format(printf, 2, 3))) void appendf(std::string& out, const char* fmt, ...) {
  char line[512];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(line, sizeof(line), fmt, args);
  va_end(args);
  out += line;
}

std::string git_commit() {
  std::string commit = "unknown";
  if (FILE* p = popen("git rev-parse --short HEAD 2>/dev/null", "r")) {
    char buf[64] = {};
    if (std::fgets(buf, sizeof(buf), p)) {
      commit = buf;
      if (!commit.empty() && commit.back() == '\n') commit.pop_back();
    }
    pclose(p);
  }
  return commit;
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
  const ClockInfo clock = measure_clock();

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
  appendf(report, "- commit: `%s`\n", git_commit().c_str());
  appendf(report, "- machine: %s\n", cpu_name().c_str());
  appendf(report, "- compiler: %s\n", compiler_name().c_str());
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
