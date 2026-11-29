#pragma once
// Monotonic nanosecond timestamps for latency measurement.

#include "core/types.hpp"

namespace lob {

/// Monotonic nanoseconds since an arbitrary point. Never goes backwards.
/// For measuring durations only: it is not wall-clock time and never feeds matching logic.
[[nodiscard]] Timestamp now_ns() noexcept;

}  // namespace lob
