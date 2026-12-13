#pragma once
// Bounded lock-free single-producer single-consumer ring buffer.

#include <atomic>
#include <cassert>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace lob {

/// Minimum distance between data written by different threads, so that they never share a cache
/// line (false sharing). 128 bytes: Apple M-series cores use 128-byte lines, and x86-64 cores
/// prefetch lines in adjacent pairs. A fixed constant rather than
/// std::hardware_destructive_interference_size, whose value GCC warns may differ between
/// compilations (-Winterference-size) and which reports 64 on Apple arm64.
inline constexpr std::size_t kFalseSharingRange = 128;

/// Bounded FIFO queue for exactly one producer thread and one consumer thread.
///
/// Rules:
/// - Capacity is a power of two, at least 1, fixed at construction (the only allocation).
/// - try_push and its overloads are called only by the producer; front, pop and try_pop only by
///   the consumer. size_approx, empty_approx and capacity may be called from any thread.
/// - Elements come out in exactly the order they went in; none is lost or duplicated.
/// - Never blocks: try_push returns false when full, front returns nullptr when empty.
/// - Everything written to an element before try_push is visible to the consumer once front or
///   try_pop returns it (release store of the tail, acquire load by the consumer; the same pair
///   in the other direction hands a slot back to the producer).
///
/// Indices count up forever (64-bit, no wrap in practice); slot = index & (capacity - 1).
/// The consumer-owned head and the producer-owned tail sit on separate cache lines. Each side
/// keeps a private copy of the other side's index and reloads it only when the copy says the
/// queue is full (producer) or empty (consumer), so in steady state a push or pop touches the
/// other thread's line rarely instead of every time.
template <typename T>
class SpscRing {
  static_assert(std::is_default_constructible_v<T>, "slots are constructed up front");
  static_assert(std::is_nothrow_move_assignable_v<T>, "a pop must not throw halfway");

 public:
  /// Throws std::invalid_argument unless capacity is a power of two (1, 2, 4, ...).
  explicit SpscRing(std::size_t capacity)
      : mask_(checked_capacity(capacity) - 1), slots_(std::make_unique<T[]>(capacity)) {}

  SpscRing(const SpscRing&) = delete;
  SpscRing& operator=(const SpscRing&) = delete;

  // ---- producer --------------------------------------------------------------------------------

  /// Copies value in. Returns false, leaving the queue unchanged, when full.
  [[nodiscard]] bool try_push(const T& value) noexcept(std::is_nothrow_copy_assignable_v<T>) {
    const std::size_t tail = tail_.load(std::memory_order_relaxed);
    if (!has_room(tail)) return false;
    slots_[tail & mask_] = value;
    tail_.store(tail + 1, std::memory_order_release);
    return true;
  }

  /// Moves value in. When full returns false and leaves value untouched.
  [[nodiscard]] bool try_push(T&& value) noexcept {
    const std::size_t tail = tail_.load(std::memory_order_relaxed);
    if (!has_room(tail)) return false;
    slots_[tail & mask_] = std::move(value);
    tail_.store(tail + 1, std::memory_order_release);
    return true;
  }

  // ---- consumer --------------------------------------------------------------------------------

  /// The oldest element, or nullptr when empty. It stays valid and in the queue until pop().
  [[nodiscard]] T* front() noexcept {
    const std::size_t head = head_.load(std::memory_order_relaxed);
    if (head == cached_tail_) {
      cached_tail_ = tail_.load(std::memory_order_acquire);
      if (head == cached_tail_) return nullptr;
    }
    return &slots_[head & mask_];
  }

  /// Removes the oldest element. Precondition: the last front() returned non-null.
  void pop() noexcept {
    const std::size_t head = head_.load(std::memory_order_relaxed);
    assert(head != cached_tail_ && "pop() on an empty queue");
    head_.store(head + 1, std::memory_order_release);
  }

  /// Moves the oldest element into out and removes it. Returns false when empty.
  [[nodiscard]] bool try_pop(T& out) noexcept {
    T* const element = front();
    if (element == nullptr) return false;
    out = std::move(*element);
    pop();
    return true;
  }

  // ---- any thread ------------------------------------------------------------------------------

  /// Number of elements at some instant during the call; exact when neither side is active.
  [[nodiscard]] std::size_t size_approx() const noexcept {
    // Head first: the tail read afterwards can only be larger, so the difference never wraps.
    const std::size_t head = head_.load(std::memory_order_acquire);
    const std::size_t tail = tail_.load(std::memory_order_acquire);
    const std::size_t size = tail - head;
    return size > capacity() ? capacity() : size;
  }
  [[nodiscard]] bool empty_approx() const noexcept { return size_approx() == 0; }
  [[nodiscard]] std::size_t capacity() const noexcept { return mask_ + 1; }

 private:
  static std::size_t checked_capacity(std::size_t capacity) {
    if (capacity == 0 || (capacity & (capacity - 1)) != 0) {
      throw std::invalid_argument("SpscRing capacity must be a power of two");
    }
    return capacity;
  }

  /// Producer side: true when slot `tail` is free, reloading the head only when it looks full.
  bool has_room(std::size_t tail) noexcept {
    if (tail - cached_head_ <= mask_) return true;
    cached_head_ = head_.load(std::memory_order_acquire);
    return tail - cached_head_ <= mask_;
  }

  // Read-only after construction, shared by both threads.
  alignas(kFalseSharingRange) const std::size_t mask_;
  const std::unique_ptr<T[]> slots_;

  // Consumer-owned line: written by the consumer, read by the producer when it looks full.
  alignas(kFalseSharingRange) std::atomic<std::size_t> head_{0};
  std::size_t cached_tail_ = 0;  // consumer's copy of tail_

  // Producer-owned line: written by the producer, read by the consumer when it looks empty.
  alignas(kFalseSharingRange) std::atomic<std::size_t> tail_{0};
  std::size_t cached_head_ = 0;  // producer's copy of head_
};

}  // namespace lob
