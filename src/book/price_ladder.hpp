#pragma once
// The price levels of one book side, stored in a contiguous array indexed by price.

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <type_traits>
#include <utility>
#include <vector>

#include "core/types.hpp"

namespace lob::book {

/// Levels of one side of a book, keyed by price.
///
/// Prices inside a window [base, base + size) live in a contiguous array (slot = price - base)
/// with a bitmap of occupied slots and a cached best slot, so lookups are one subtraction and
/// finding the next level after the best one empties scans 64 slots per step. The window starts
/// at kInitialWindow slots around the first price, re-centers when the side is empty, and
/// doubles (up to kMaxWindow) to cover a price outside it. A price that cannot fit in one
/// window with the rest of the side (a stray far-away quote) goes to an ordered overflow map
/// instead, so it never forces a huge allocation. Every price is in exactly one of the two.
///
/// `Level` must be default-constructible and movable without invalidating iterators into it
/// (node-based containers are), and provide `bool empty() const`. A level returned by
/// get_or_create() must be non-empty before the next call into the ladder, and erase() must be
/// called as soon as a level becomes empty.
template <class Level, Side kSide>
class PriceLadder {
 public:
  static constexpr std::size_t kInitialWindow = 256;
  static constexpr std::size_t kMaxWindow = std::size_t{1} << 20;
  /// Prices outside [-kPriceLimit, kPriceLimit] always use the overflow map, which keeps all
  /// window arithmetic far from int64 overflow.
  static constexpr Price kPriceLimit = Price{1} << 62;

  /// The level at `price`, or nullptr.
  [[nodiscard]] Level* find(Price price) {
    if (const auto slot = slot_of(price); slot < levels_.size()) {
      return is_set(slot) ? &levels_[slot] : nullptr;
    }
    if (overflow_.empty()) return nullptr;
    const auto found = overflow_.find(price);
    return found == overflow_.end() ? nullptr : &found->second;
  }
  [[nodiscard]] const Level* find(Price price) const {
    return const_cast<PriceLadder*>(this)->find(price);
  }

  /// The level at `price`, created empty if absent. May move the window (levels keep their
  /// contents; references to levels are invalidated).
  Level& get_or_create(Price price) {
    auto slot = slot_of(price);
    if (slot >= levels_.size()) {
      if (!overflow_.empty()) {
        if (const auto found = overflow_.find(price); found != overflow_.end()) {
          return found->second;
        }
      }
      if (!fit_window(price)) return overflow_[price];
      slot = slot_of(price);
    }
    if (!is_set(slot)) {
      set_bit(slot);
      ++count_;
      if (best_ == kNone || better_slot(slot, best_)) best_ = slot;
    }
    return levels_[slot];
  }

  /// Forgets the (now empty) level at `price`. The level must exist.
  void erase(Price price) {
    if (const auto slot = slot_of(price); slot < levels_.size()) {
      clear_bit(slot);
      --count_;
      if (slot == best_) best_ = next_worse(slot);
      return;
    }
    overflow_.erase(price);
  }

  [[nodiscard]] bool empty() const { return count_ == 0 && overflow_.empty(); }

  /// Number of non-empty levels.
  [[nodiscard]] std::size_t level_count() const { return count_ + overflow_.size(); }

  /// Best price. The side must not be empty.
  [[nodiscard]] Price best_price() const {
    if (count_ == 0) return overflow_.begin()->first;
    const Price in_window = price_of(best_);
    if (!overflow_.empty() && better(overflow_.begin()->first, in_window)) {
      return overflow_.begin()->first;
    }
    return in_window;
  }

  /// Level at the best price. The side must not be empty.
  [[nodiscard]] const Level& best_level() const {
    if (count_ == 0) return overflow_.begin()->second;
    if (!overflow_.empty() && better(overflow_.begin()->first, price_of(best_))) {
      return overflow_.begin()->second;
    }
    return levels_[best_];
  }

  /// Calls fn(Price, const Level&) for each level, best price first, until fn returns false.
  template <class Fn>
  void for_each(Fn&& fn) const {
    std::size_t slot = best_;
    auto far = overflow_.begin();
    while (true) {
      const bool has_near = slot != kNone;
      const bool has_far = far != overflow_.end();
      if (!has_near && !has_far) return;
      if (has_near && (!has_far || better(price_of(slot), far->first))) {
        if (!fn(price_of(slot), levels_[slot])) return;
        slot = next_worse(slot);
      } else {
        if (!fn(far->first, far->second)) return;
        ++far;
      }
    }
  }

  /// Checks the ladder's own bookkeeping: the bitmap matches non-empty slots, the count and
  /// cached best are right, and no overflow level is empty or inside the window.
  [[nodiscard]] bool check() const {
    if (bits_.size() * 64 != levels_.size()) return false;
    std::size_t occupied = 0;
    for (std::size_t slot = 0; slot < levels_.size(); ++slot) {
      if (is_set(slot) == levels_[slot].empty()) return false;
      occupied += is_set(slot) ? 1 : 0;
    }
    if (occupied != count_) return false;
    const std::size_t expected_best =
        levels_.empty() ? kNone : (kSide == Side::Buy ? scan_down(levels_.size() - 1) : scan_up(0));
    if (best_ != expected_best) return false;
    for (const auto& [price, level] : overflow_) {
      if (level.empty() || slot_of(price) < levels_.size()) return false;
    }
    return true;
  }

 private:
  static constexpr std::size_t kNone = static_cast<std::size_t>(-1);
  using Compare = std::conditional_t<kSide == Side::Buy, std::greater<>, std::less<>>;

  static constexpr bool better(Price a, Price b) { return Compare{}(a, b); }
  static constexpr bool better_slot(std::size_t a, std::size_t b) {
    return kSide == Side::Buy ? a > b : a < b;
  }

  /// Slot of `price`, or a value >= levels_.size() when it is outside the window. Unsigned
  /// arithmetic wraps, so prices below base map to huge slots too.
  [[nodiscard]] std::size_t slot_of(Price price) const {
    return static_cast<std::size_t>(static_cast<std::uint64_t>(price) -
                                    static_cast<std::uint64_t>(base_));
  }
  [[nodiscard]] Price price_of(std::size_t slot) const { return base_ + static_cast<Price>(slot); }

  [[nodiscard]] bool is_set(std::size_t slot) const {
    return ((bits_[slot >> 6] >> (slot & 63)) & 1) != 0;
  }
  void set_bit(std::size_t slot) { bits_[slot >> 6] |= std::uint64_t{1} << (slot & 63); }
  void clear_bit(std::size_t slot) { bits_[slot >> 6] &= ~(std::uint64_t{1} << (slot & 63)); }

  /// Highest occupied slot <= `slot`, or kNone.
  [[nodiscard]] std::size_t scan_down(std::size_t slot) const {
    std::size_t word = slot >> 6;
    std::uint64_t bits = bits_[word] & (~std::uint64_t{0} >> (63 - (slot & 63)));
    while (true) {
      if (bits != 0) return (word << 6) + 63 - static_cast<std::size_t>(std::countl_zero(bits));
      if (word == 0) return kNone;
      bits = bits_[--word];
    }
  }

  /// Lowest occupied slot >= `slot`, or kNone.
  [[nodiscard]] std::size_t scan_up(std::size_t slot) const {
    if (slot >= levels_.size()) return kNone;
    std::size_t word = slot >> 6;
    std::uint64_t bits = bits_[word] & (~std::uint64_t{0} << (slot & 63));
    while (true) {
      if (bits != 0) return (word << 6) + static_cast<std::size_t>(std::countr_zero(bits));
      if (++word == bits_.size()) return kNone;
      bits = bits_[word];
    }
  }

  /// The next occupied slot after `slot` in best-to-worst order, or kNone.
  [[nodiscard]] std::size_t next_worse(std::size_t slot) const {
    if constexpr (kSide == Side::Buy) {
      return slot == 0 ? kNone : scan_down(slot - 1);
    } else {
      return scan_up(slot + 1);
    }
  }

  /// Moves the window so it covers `price` and every occupied slot. Returns false (window
  /// unchanged) when that would take more than kMaxWindow slots.
  bool fit_window(Price price) {
    if (price < -kPriceLimit || price > kPriceLimit) return false;
    std::size_t size = std::max(levels_.size(), kInitialWindow);
    if (count_ == 0) {
      relocate(price - static_cast<Price>(size / 2), size);
      return true;
    }
    const std::size_t low_slot = kSide == Side::Buy ? scan_up(0) : best_;
    const std::size_t high_slot = kSide == Side::Buy ? best_ : scan_down(levels_.size() - 1);
    const Price low = std::min(price_of(low_slot), price);
    const Price high = std::max(price_of(high_slot), price);
    const auto needed = static_cast<std::size_t>(high - low) + 1;
    if (needed > kMaxWindow) return false;
    while (size < 2 * needed && size < kMaxWindow) size *= 2;
    relocate(low - static_cast<Price>((size - needed) / 2), size);
    return true;
  }

  /// Rebuilds the window as [new_base, new_base + new_size). Every occupied slot must fit.
  /// Overflow levels that fall inside the new window move into it.
  void relocate(Price new_base, std::size_t new_size) {
    std::vector<Level> levels(new_size);
    std::vector<std::uint64_t> bits(new_size / 64);
    const auto place = [&](Price price, Level&& level) {
      const auto slot = static_cast<std::size_t>(price - new_base);
      levels[slot] = std::move(level);
      bits[slot >> 6] |= std::uint64_t{1} << (slot & 63);
    };
    for (std::size_t slot = best_; slot != kNone; slot = next_worse(slot)) {
      place(price_of(slot), std::move(levels_[slot]));
    }
    std::size_t count = count_;
    for (auto it = overflow_.begin(); it != overflow_.end();) {
      if (it->first >= new_base && it->first - new_base < static_cast<Price>(new_size)) {
        place(it->first, std::move(it->second));
        ++count;
        it = overflow_.erase(it);
      } else {
        ++it;
      }
    }
    levels_ = std::move(levels);
    bits_ = std::move(bits);
    base_ = new_base;
    count_ = count;
    best_ = count_ == 0 ? kNone : (kSide == Side::Buy ? scan_down(levels_.size() - 1) : scan_up(0));
  }

  std::vector<Level> levels_;        ///< levels_[slot] is the level at price base_ + slot.
  std::vector<std::uint64_t> bits_;  ///< Bit `slot` set iff levels_[slot] is non-empty.
  Price base_ = 0;
  std::size_t count_ = 0;                     ///< Occupied slots in the window.
  std::size_t best_ = kNone;                  ///< Best occupied slot in the window, or kNone.
  std::map<Price, Level, Compare> overflow_;  ///< Levels outside the window, best first.
};

}  // namespace lob::book
