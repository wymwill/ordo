// Throughput and round-trip latency of lob::SpscRing between two threads.
//
//   bench_spsc [--items N] [--capacity C] [--reps R] [--round-trips M] [--cpus P,C] [--out FILE]
//
// Three rings run the same code paths so the effect of each design choice is visible:
//   packed   head and tail on one cache line, each side loads the other's index on every call
//   padded   head and tail on separate cache lines, still loading the other's index every call
//   SpscRing separate lines plus a cached copy of the other side's index (src/core/spsc_ring.hpp)
//
// 1. throughput: a producer thread pushes N sequence numbers as fast as it can, the consumer pops
//    and checks each one; time from start to the last pop, median of R runs. Two payloads: an
//    8-byte integer and a 64-byte message.
// 2. round trip: one thread pushes a message into ring A, a second thread echoes it into ring B,
//    the first waits for it. Each round trip is timed with two clock reads; only one message is
//    in flight, so there is no queueing. One-way latency is about half the round trip.
//
// Threads spin; they never sleep. --cpus pins producer and consumer on Linux. macOS cannot pin
// threads, so both are given the user-interactive QoS class, which favours performance cores.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

#if defined(__APPLE__)
#include <pthread/qos.h>
#elif defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

#include "core/spsc_ring.hpp"
#include "environment.hpp"

namespace {

using bench::appendf;
using bench::Clock;

// ---- comparison rings ---------------------------------------------------------------------------

/// Same algorithm as SpscRing without the cached indices: every push loads the head and every
/// pop loads the tail. kPadded puts head and tail on separate cache lines.
template <typename T, bool kPadded>
class UncachedRing {
 public:
  explicit UncachedRing(std::size_t capacity)
      : mask_(capacity - 1), slots_(std::make_unique<T[]>(capacity)) {}

  bool try_push(const T& value) noexcept {
    const std::size_t tail = tail_.load(std::memory_order_relaxed);
    if (tail - head_.load(std::memory_order_acquire) > mask_) return false;
    slots_[tail & mask_] = value;
    tail_.store(tail + 1, std::memory_order_release);
    return true;
  }

  T* front() noexcept {
    const std::size_t head = head_.load(std::memory_order_relaxed);
    if (head == tail_.load(std::memory_order_acquire)) return nullptr;
    return &slots_[head & mask_];
  }

  void pop() noexcept {
    head_.store(head_.load(std::memory_order_relaxed) + 1, std::memory_order_release);
  }

 private:
  static constexpr std::size_t kAlign =
      kPadded ? lob::kFalseSharingRange : alignof(std::atomic<std::size_t>);
  alignas(kAlign) const std::size_t mask_;
  const std::unique_ptr<T[]> slots_;
  alignas(kAlign) std::atomic<std::size_t> head_{0};
  alignas(kAlign) std::atomic<std::size_t> tail_{0};
};

template <typename T>
using PackedRing = UncachedRing<T, false>;
template <typename T>
using PaddedRing = UncachedRing<T, true>;

// ---- payloads -----------------------------------------------------------------------------------

struct alignas(64) Message64 {
  std::uint64_t seq = 0;
  std::uint64_t body[7] = {};
};
static_assert(sizeof(Message64) == 64);

template <typename T>
T make_payload(std::uint64_t seq) {
  if constexpr (std::is_same_v<T, Message64>) {
    Message64 m;
    m.seq = seq;
    for (auto& word : m.body) word = seq;
    return m;
  } else {
    return seq;
  }
}

template <typename T>
bool payload_ok(const T& value, std::uint64_t seq) {
  if constexpr (std::is_same_v<T, Message64>) {
    return value.seq == seq && value.body[0] == seq && value.body[6] == seq;
  } else {
    return value == seq;
  }
}

// ---- threads ------------------------------------------------------------------------------------

struct Options {
  std::uint64_t items = 20'000'000;
  std::size_t capacity = 1024;
  int reps = 5;
  std::uint64_t round_trips = 1'000'000;
  int cpu_producer = -1;
  int cpu_consumer = -1;
  std::string out;
};

/// Pins the calling thread to `cpu` on Linux (when cpu >= 0); raises its QoS class on macOS.
/// Returns false when pinning was requested and failed.
bool tune_thread(int cpu) {
#if defined(__linux__)
  if (cpu < 0) return true;
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(cpu, &set);
  return pthread_setaffinity_np(pthread_self(), sizeof(set), &set) == 0;
#elif defined(__APPLE__)
  (void)cpu;
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
  return true;
#else
  (void)cpu;
  return true;
#endif
}

struct ThroughputResult {
  double ns_per_item = 0;
  std::uint64_t errors = 0;
};

template <template <typename> class Ring, typename T>
ThroughputResult run_throughput(const Options& opt) {
  Ring<T> ring(opt.capacity);
  std::atomic<bool> ready{false};
  std::atomic<bool> go{false};
  const std::uint64_t items = opt.items;

  std::thread producer([&] {
    tune_thread(opt.cpu_producer);
    ready.store(true, std::memory_order_release);
    while (!go.load(std::memory_order_acquire)) {
    }
    for (std::uint64_t i = 0; i < items; ++i) {
      const T value = make_payload<T>(i);
      while (!ring.try_push(value)) {
      }
    }
  });

  tune_thread(opt.cpu_consumer);
  while (!ready.load(std::memory_order_acquire)) {
  }
  ThroughputResult result;
  const auto start = Clock::now();
  go.store(true, std::memory_order_release);
  for (std::uint64_t i = 0; i < items;) {
    T* value = ring.front();
    if (value == nullptr) continue;
    result.errors += !payload_ok(*value, i);
    ring.pop();
    ++i;
  }
  const auto stop = Clock::now();
  producer.join();
  result.ns_per_item =
      std::chrono::duration<double, std::nano>(stop - start).count() / static_cast<double>(items);
  return result;
}

template <template <typename> class Ring>
std::vector<std::uint32_t> run_round_trips(const Options& opt) {
  constexpr std::size_t kCapacity = 64;
  const std::uint64_t warmup = opt.round_trips / 10;
  const std::uint64_t total = warmup + opt.round_trips;
  Ring<std::uint64_t> request(kCapacity);
  Ring<std::uint64_t> reply(kCapacity);

  std::thread echo([&] {
    tune_thread(opt.cpu_consumer);
    for (std::uint64_t i = 0; i < total; ++i) {
      std::uint64_t* value = nullptr;
      while ((value = request.front()) == nullptr) {
      }
      const std::uint64_t v = *value;
      request.pop();
      while (!reply.try_push(v)) {
      }
    }
  });

  tune_thread(opt.cpu_producer);
  std::vector<std::uint32_t> samples;
  samples.reserve(opt.round_trips);
  for (std::uint64_t i = 0; i < total; ++i) {
    const auto start = Clock::now();
    while (!request.try_push(i)) {
    }
    std::uint64_t* value = nullptr;
    while ((value = reply.front()) == nullptr) {
    }
    reply.pop();
    const auto stop = Clock::now();
    if (i >= warmup) {
      const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count();
      samples.push_back(static_cast<std::uint32_t>(std::clamp<long long>(ns, 0, UINT32_MAX)));
    }
  }
  echo.join();
  std::sort(samples.begin(), samples.end());
  return samples;
}

// ---- report -------------------------------------------------------------------------------------

std::uint32_t nearest_rank(const std::vector<std::uint32_t>& sorted, double q) {
  if (sorted.empty()) return 0;
  auto rank = static_cast<std::size_t>(q * static_cast<double>(sorted.size()) + 0.999999);
  rank = std::clamp<std::size_t>(rank, 1, sorted.size());
  return sorted[rank - 1];
}

template <template <typename> class Ring, typename T>
void report_throughput(const Options& opt, const char* ring_name, const char* payload,
                       std::string& report, std::uint64_t& errors) {
  std::vector<double> runs;
  for (int r = 0; r < opt.reps; ++r) {
    const ThroughputResult result = run_throughput<Ring, T>(opt);
    errors += result.errors;
    runs.push_back(result.ns_per_item);
  }
  std::sort(runs.begin(), runs.end());
  const double median = runs[runs.size() / 2];
  appendf(report, "| %s | %s | %.2f | %.1f | %.2f-%.2f |\n", ring_name, payload, median,
          1000.0 / median, runs.front(), runs.back());
  std::fprintf(stderr, "throughput %s %s: %.2f ns/item\n", ring_name, payload, median);
}

template <template <typename> class Ring>
void report_latency(const Options& opt, const char* ring_name, std::string& report) {
  const std::vector<std::uint32_t> s = run_round_trips<Ring>(opt);
  appendf(report, "| %s | %u | %u | %u | %u | %u |\n", ring_name, nearest_rank(s, 0.50),
          nearest_rank(s, 0.90), nearest_rank(s, 0.99), nearest_rank(s, 0.999), s.back());
  std::fprintf(stderr, "round trip %s: p50 %u ns\n", ring_name, nearest_rank(s, 0.50));
}

bool parse_args(int argc, char** argv, Options& opt) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool has_value = i + 1 < argc;
    if (arg == "--items" && has_value) {
      opt.items = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--capacity" && has_value) {
      opt.capacity = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--reps" && has_value) {
      opt.reps = std::atoi(argv[++i]);
    } else if (arg == "--round-trips" && has_value) {
      opt.round_trips = std::strtoull(argv[++i], nullptr, 10);
    } else if (arg == "--cpus" && has_value) {
      if (std::sscanf(argv[++i], "%d,%d", &opt.cpu_producer, &opt.cpu_consumer) != 2) return false;
    } else if (arg == "--out" && has_value) {
      opt.out = argv[++i];
    } else {
      return false;
    }
  }
  const bool power_of_two = opt.capacity != 0 && (opt.capacity & (opt.capacity - 1)) == 0;
  return power_of_two && opt.items > 0 && opt.reps > 0 && opt.round_trips > 0;
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  if (!parse_args(argc, argv, opt)) {
    std::fprintf(stderr,
                 "usage: bench_spsc [--items N] [--capacity C (power of two)] [--reps R] "
                 "[--round-trips M] [--cpus P,C] [--out FILE]\n");
    return 2;
  }
#ifndef NDEBUG
  std::fprintf(stderr, "warning: assertions are enabled; build with the release preset\n");
#endif
#if defined(__linux__)
  const bool pinned = opt.cpu_producer >= 0;
  if (pinned && (!tune_thread(opt.cpu_producer) || !tune_thread(opt.cpu_consumer))) {
    std::fprintf(stderr, "bench_spsc: cannot pin to cpus %d,%d\n", opt.cpu_producer,
                 opt.cpu_consumer);
    return 2;
  }
#endif

  const bench::ClockInfo clock = bench::measure_clock();
  std::uint64_t errors = 0;

  std::string report;
  appendf(report, "# Ordo SPSC ring benchmark\n\n");
  appendf(report, "- commit: `%s`\n", bench::git_commit().c_str());
  appendf(report, "- machine: %s, %u hardware threads\n", bench::cpu_name().c_str(),
          std::thread::hardware_concurrency());
  appendf(report, "- compiler: %s\n", bench::compiler_name().c_str());
#if defined(__linux__)
  if (pinned) {
    appendf(report, "- threads: pinned, producer on cpu %d, consumer on cpu %d\n", opt.cpu_producer,
            opt.cpu_consumer);
  } else {
    appendf(report, "- threads: not pinned (pass --cpus P,C)\n");
  }
#elif defined(__APPLE__)
  appendf(report, "- threads: not pinned (macOS has no affinity API), QoS user-interactive\n");
#endif
  appendf(report, "- clock: steady_clock, resolution %.1f ns, %.1f ns per read\n\n",
          clock.resolution_ns, clock.read_cost_ns);

  appendf(report, "## Throughput\n\n");
  appendf(report,
          "%" PRIu64
          " items through a %zu-slot ring, producer and consumer on two threads, "
          "median of %d runs.\n\n",
          opt.items, opt.capacity, opt.reps);
  appendf(report, "| Ring | Payload | ns/item | M items/s | range (ns/item) |\n");
  appendf(report, "|---|---|---:|---:|---:|\n");
  report_throughput<PackedRing, std::uint64_t>(opt, "packed", "8 B", report, errors);
  report_throughput<PaddedRing, std::uint64_t>(opt, "padded", "8 B", report, errors);
  report_throughput<lob::SpscRing, std::uint64_t>(opt, "SpscRing", "8 B", report, errors);
  report_throughput<PackedRing, Message64>(opt, "packed", "64 B", report, errors);
  report_throughput<PaddedRing, Message64>(opt, "padded", "64 B", report, errors);
  report_throughput<lob::SpscRing, Message64>(opt, "SpscRing", "64 B", report, errors);

  appendf(report, "\n## Round trip (ns)\n\n");
  appendf(report,
          "%" PRIu64 " round trips after %" PRIu64
          " warm-up, one message in flight. Each sample includes one clock read and is a "
          "multiple of the clock resolution.\n\n",
          opt.round_trips, opt.round_trips / 10);
  appendf(report, "| Ring | p50 | p90 | p99 | p99.9 | max |\n");
  appendf(report, "|---|---:|---:|---:|---:|---:|\n");
  report_latency<PackedRing>(opt, "packed", report);
  report_latency<PaddedRing>(opt, "padded", report);
  report_latency<lob::SpscRing>(opt, "SpscRing", report);

  appendf(report, "\nsequence errors: %" PRIu64 "\n", errors);

  std::fputs(report.c_str(), stdout);
  if (!opt.out.empty()) {
    FILE* f = std::fopen(opt.out.c_str(), "w");
    if (f == nullptr) {
      std::fprintf(stderr, "bench_spsc: cannot write %s\n", opt.out.c_str());
      return 2;
    }
    std::fputs(report.c_str(), f);
    std::fclose(f);
  }
  return errors == 0 ? 0 : 1;
}
