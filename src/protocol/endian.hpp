#pragma once
// Explicit little-endian loads and stores for the wire codecs: correct on any host, and compiled
// to a single unaligned load/store on little-endian targets.

#include <cstddef>
#include <type_traits>

namespace lob::protocol::detail {

template <typename T>
[[nodiscard]] T load_le(const std::byte* p) noexcept {
  using U = std::make_unsigned_t<T>;
  U value = 0;
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    value |= static_cast<U>(static_cast<U>(p[i]) << (8 * i));
  }
  return static_cast<T>(value);
}

template <typename T>
void store_le(std::byte* p, T value) noexcept {
  using U = std::make_unsigned_t<T>;
  const auto bits = static_cast<U>(value);
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    p[i] = static_cast<std::byte>((bits >> (8 * i)) & 0xFFU);
  }
}

[[nodiscard]] inline bool all_zero(const std::byte* p, std::size_t n) noexcept {
  for (std::size_t i = 0; i < n; ++i) {
    if (p[i] != std::byte{0}) return false;
  }
  return true;
}

inline void zero(std::byte* p, std::size_t n) noexcept {
  for (std::size_t i = 0; i < n; ++i) p[i] = std::byte{0};
}

}  // namespace lob::protocol::detail
