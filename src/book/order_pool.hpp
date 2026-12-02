#pragma once
// Fixed-size order slots addressed by 32-bit index, with a free list. Slots carry prev/next links
// so a price level can chain its orders into an intrusive FIFO without allocating.

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace lob::book {

/// A slab of `T` slots addressed by index. Freed slots are reused before new ones, so once the
/// pool has grown to the peak number of live objects, allocate() and release() never touch the
/// heap. Indices stay valid when the pool grows; references and pointers into it do not.
template <class T>
class SlotPool {
 public:
  using Index = std::uint32_t;
  static constexpr Index kNull = std::numeric_limits<Index>::max();

  /// One slot: the value plus the links of whatever intrusive list it is in. A free slot uses
  /// `next` as the free-list link.
  struct Slot {
    T value{};
    Index prev = kNull;
    Index next = kNull;
  };

  /// Preallocates `capacity` slots (at least 1).
  explicit SlotPool(std::size_t capacity) { slots_.resize(capacity == 0 ? 1 : capacity); }

  /// A slot holding `value` with both links set to kNull. Doubles the slab when every slot is in
  /// use, which is the only time it allocates.
  Index allocate(const T& value) {
    Index index = free_head_;
    if (index != kNull) {
      free_head_ = slots_[index].next;
    } else {
      if (used_ == slots_.size()) {
        assert(slots_.size() < kNull / 2);
        slots_.resize(slots_.size() * 2);
      }
      index = static_cast<Index>(used_++);
    }
    Slot& slot = slots_[index];
    slot.value = value;
    slot.prev = kNull;
    slot.next = kNull;
    ++live_;
    return index;
  }

  /// Returns the slot to the free list. It must be live.
  void release(Index index) {
    slots_[index].next = free_head_;
    free_head_ = index;
    --live_;
  }

  [[nodiscard]] Slot& operator[](Index index) { return slots_[index]; }
  [[nodiscard]] const Slot& operator[](Index index) const { return slots_[index]; }

  /// Live slots.
  [[nodiscard]] std::size_t size() const { return live_; }
  /// Slots allocated from the heap, live or free.
  [[nodiscard]] std::size_t capacity() const { return slots_.size(); }

 private:
  std::vector<Slot> slots_;
  Index free_head_ = kNull;  ///< Most recently released slot, or kNull.
  std::size_t used_ = 0;     ///< Slots [0, used_) have been handed out at least once.
  std::size_t live_ = 0;
};

}  // namespace lob::book
