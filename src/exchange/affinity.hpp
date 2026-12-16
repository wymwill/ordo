#pragma once
// Pinning the calling thread to one CPU core.

namespace lob::exchange {

/// Linux: binds the calling thread to core `cpu` (pthread_setaffinity_np) and returns true on
/// success. macOS has no thread-to-core binding: the thread is given the user-interactive QoS
/// class instead, which favours performance cores, and the result is false. cpu < 0 pins
/// nothing and returns false.
bool pin_current_thread(int cpu) noexcept;

/// true where pin_current_thread can bind a thread to a core.
[[nodiscard]] constexpr bool thread_pinning_supported() noexcept {
#if defined(__linux__)
  return true;
#else
  return false;
#endif
}

}  // namespace lob::exchange
