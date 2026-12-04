#pragma once
// Order id -> pool slot, as one flat open-addressing table.

#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "core/types.hpp"

namespace lob::book {

/// Hash map from OrderId to a 32-bit slot index, stored in one contiguous array.
///
/// Linear probing over a power-of-two table, kept at most half full. A lookup hashes the id
/// (Fibonacci hashing: multiply, keep the top bits) and scans forward from that home bucket to
/// the id or an empty bucket. Erase uses backward-shift deletion: later entries of the same probe
/// run move back into the hole, so there are no tombstones and lookups never slow down with
/// churn. The table allocates only when it grows; once it has held its peak number of ids,
/// insert and erase never touch the heap.
///
/// Every OrderId is a valid key. kNoSlot marks an empty bucket, so it cannot be stored as a value.
class IdIndex {
 public:
  using Slot = std::uint32_t;
  static constexpr Slot kNoSlot = std::numeric_limits<Slot>::max();

  /// Room for `expected` ids before the first growth.
  explicit IdIndex(std::size_t expected = 0) { rehash(buckets_for(expected)); }

  /// The slot stored for `id`, or kNoSlot.
  [[nodiscard]] Slot find(OrderId id) const {
    for (std::size_t i = home(id);; i = (i + 1) & mask_) {
      const Entry& e = table_[i];
      if (e.slot == kNoSlot) return kNoSlot;
      if (e.id == id) return e.slot;
    }
  }

  /// Stores id -> slot. Returns false and changes nothing if `id` is already present.
  bool insert(OrderId id, Slot slot) {
    assert(slot != kNoSlot);
    if ((size_ + 1) * 2 > table_.size()) rehash(table_.size() * 2);
    std::size_t i = home(id);
    for (; table_[i].slot != kNoSlot; i = (i + 1) & mask_) {
      if (table_[i].id == id) return false;
    }
    table_[i] = Entry{.id = id, .slot = slot};
    ++size_;
    return true;
  }

  /// Removes `id`. Returns false if it was not present.
  bool erase(OrderId id) {
    std::size_t hole = home(id);
    for (;; hole = (hole + 1) & mask_) {
      if (table_[hole].slot == kNoSlot) return false;
      if (table_[hole].id == id) break;
    }
    // Backward shift: walk the rest of the run and move back every entry whose probe path
    // passes through the hole (its home is not between the hole and its current bucket).
    for (std::size_t j = (hole + 1) & mask_; table_[j].slot != kNoSlot; j = (j + 1) & mask_) {
      const std::size_t distance = (j - home(table_[j].id)) & mask_;
      if (distance >= ((j - hole) & mask_)) {
        table_[hole] = table_[j];
        hole = j;
      }
    }
    table_[hole].slot = kNoSlot;
    --size_;
    return true;
  }

  [[nodiscard]] std::size_t size() const { return size_; }
  [[nodiscard]] bool empty() const { return size_ == 0; }
  /// Number of buckets (a power of two).
  [[nodiscard]] std::size_t bucket_count() const { return table_.size(); }

 private:
  struct Entry {
    OrderId id{};
    Slot slot = kNoSlot;
  };

  static constexpr std::size_t kMinBuckets = 16;

  static std::size_t buckets_for(std::size_t expected) {
    return std::bit_ceil(expected * 2 < kMinBuckets ? kMinBuckets : expected * 2);
  }

  [[nodiscard]] std::size_t home(OrderId id) const {
    return static_cast<std::size_t>((id * 0x9E3779B97F4A7C15ULL) >> shift_);
  }

  void rehash(std::size_t buckets) {
    std::vector<Entry> old(buckets);
    old.swap(table_);
    mask_ = buckets - 1;
    shift_ = 64 - std::countr_zero(buckets);
    for (const Entry& e : old) {
      if (e.slot == kNoSlot) continue;
      std::size_t i = home(e.id);
      while (table_[i].slot != kNoSlot) i = (i + 1) & mask_;
      table_[i] = e;
    }
  }

  std::vector<Entry> table_;
  std::size_t mask_ = 0;
  int shift_ = 64;
  std::size_t size_ = 0;
};

}  // namespace lob::book
