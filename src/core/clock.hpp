#pragma once
// Timestamps for latency measurement. The benchmark may swap the implementation for a cycle counter
// (rdtsc on x86, cntvct_el0 on arm64); callers only ever see now_ns().

#include "core/types.hpp"

namespace lob {

/// Monotonic nanoseconds since an arbitrary point. Never goes backwards.
/// For measuring durations only: it is not wall-clock time and never feeds matching logic.
[[nodiscard]] Timestamp now_ns() noexcept;

}  // namespace lob
