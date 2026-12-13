#pragma once
// Clock, machine, compiler and commit for benchmark reports.

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif

namespace bench {

using Clock = std::chrono::steady_clock;

// ---- clock --------------------------------------------------------------------------------------

struct ClockInfo {
  double resolution_ns = 0;  ///< smallest non-zero step between two reads
  double read_cost_ns = 0;   ///< mean cost of one Clock::now(), from a batch of reads
};

inline volatile std::int64_t g_clock_sink = 0;

inline ClockInfo measure_clock() {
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

// ---- environment --------------------------------------------------------------------------------

inline std::string cpu_name() {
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

inline std::string compiler_name() {
#if defined(__clang__)
  return std::string("clang ") + __clang_version__;
#elif defined(__GNUC__)
  return std::string("GCC ") + __VERSION__;
#else
  return "unknown compiler";
#endif
}

__attribute__((format(printf, 2, 3))) inline void appendf(std::string& out, const char* fmt, ...) {
  char line[512];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(line, sizeof(line), fmt, args);
  va_end(args);
  out += line;
}

inline std::string git_commit() {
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

}  // namespace bench
