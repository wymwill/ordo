#include "protocol/codec.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <variant>

namespace lob::protocol {
namespace {

// Field offsets inside each message. They must agree with the structs in messages.hpp;
// the static_asserts below check that, so the byte-level code and the structs cannot drift.
constexpr std::size_t kSeqOff = 0;
constexpr std::size_t kLengthOff = 8;
constexpr std::size_t kTypeOff = 10;
constexpr std::size_t kHeaderReservedOff = 11;
constexpr std::size_t kBodyOff = sizeof(MsgHeader);

static_assert(offsetof(MsgHeader, seq) == kSeqOff);
static_assert(offsetof(MsgHeader, length) == kLengthOff);
static_assert(offsetof(MsgHeader, type) == kTypeOff);
static_assert(offsetof(MsgHeader, reserved) == kHeaderReservedOff);
static_assert(offsetof(NewOrderMsg, id) == kBodyOff);
static_assert(offsetof(NewOrderMsg, price) == 24);
static_assert(offsetof(NewOrderMsg, qty) == 32);
static_assert(offsetof(NewOrderMsg, client) == 36);
static_assert(offsetof(NewOrderMsg, side) == 40);
static_assert(offsetof(NewOrderMsg, order_type) == 41);
static_assert(offsetof(NewOrderMsg, reserved) == 42);
static_assert(offsetof(CancelMsg, id) == kBodyOff);
static_assert(offsetof(ModifyMsg, id) == kBodyOff);
static_assert(offsetof(ModifyMsg, new_price) == 24);
static_assert(offsetof(ModifyMsg, new_qty) == 32);
static_assert(offsetof(ModifyMsg, reserved) == 36);

// Explicit little-endian loads and stores: correct on any host, and compiled to a single
// unaligned load/store on little-endian targets.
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

[[nodiscard]] bool all_zero(const std::byte* p, std::size_t n) noexcept {
  for (std::size_t i = 0; i < n; ++i) {
    if (p[i] != std::byte{0}) return false;
  }
  return true;
}

void write_header(std::byte* p, SeqNum seq, std::uint16_t length, MsgType type) noexcept {
  store_le(p + kSeqOff, seq);
  store_le(p + kLengthOff, length);
  store_le(p + kTypeOff, static_cast<std::uint8_t>(type));
  for (std::size_t i = 0; i < sizeof(MsgHeader::reserved); ++i) {
    p[kHeaderReservedOff + i] = std::byte{0};
  }
}

[[nodiscard]] constexpr std::size_t message_size(MsgType type) noexcept {
  switch (type) {
    case MsgType::NewOrder:
      return sizeof(NewOrderMsg);
    case MsgType::Cancel:
      return sizeof(CancelMsg);
    case MsgType::Modify:
      return sizeof(ModifyMsg);
  }
  return 0;
}

[[nodiscard]] DecodeResult malformed() noexcept { return {.status = DecodeStatus::Malformed}; }

}  // namespace

DecodeResult decode(std::span<const std::byte> bytes) {
  if (bytes.size() < sizeof(MsgHeader)) return {.status = DecodeStatus::NeedMore};

  const std::byte* p = bytes.data();
  const auto seq = load_le<SeqNum>(p + kSeqOff);
  const auto length = load_le<std::uint16_t>(p + kLengthOff);
  const auto type = static_cast<MsgType>(load_le<std::uint8_t>(p + kTypeOff));

  // Header checks come first so a bad header is reported without waiting for more bytes.
  const std::size_t expected = message_size(type);
  if (expected == 0 || length != expected) return malformed();
  if (!all_zero(p + kHeaderReservedOff, sizeof(MsgHeader::reserved))) return malformed();
  if (bytes.size() < expected) return {.status = DecodeStatus::NeedMore};

  DecodeResult result{.status = DecodeStatus::Ok, .seq = seq, .consumed = expected};
  switch (type) {
    case MsgType::NewOrder: {
      const auto side = load_le<std::uint8_t>(p + offsetof(NewOrderMsg, side));
      const auto order_type = load_le<std::uint8_t>(p + offsetof(NewOrderMsg, order_type));
      if (side > static_cast<std::uint8_t>(Side::Sell)) return malformed();
      if (order_type > static_cast<std::uint8_t>(matching::OrderType::FillOrKill)) {
        return malformed();
      }
      if (!all_zero(p + offsetof(NewOrderMsg, reserved), sizeof(NewOrderMsg::reserved))) {
        return malformed();
      }
      result.command = matching::NewOrder{
          .id = load_le<OrderId>(p + offsetof(NewOrderMsg, id)),
          .client = load_le<ClientId>(p + offsetof(NewOrderMsg, client)),
          .side = static_cast<Side>(side),
          .type = static_cast<matching::OrderType>(order_type),
          .price = load_le<Price>(p + offsetof(NewOrderMsg, price)),
          .qty = load_le<Qty>(p + offsetof(NewOrderMsg, qty)),
      };
      break;
    }
    case MsgType::Cancel:
      result.command = matching::CancelOrder{.id = load_le<OrderId>(p + offsetof(CancelMsg, id))};
      break;
    case MsgType::Modify:
      if (!all_zero(p + offsetof(ModifyMsg, reserved), sizeof(ModifyMsg::reserved))) {
        return malformed();
      }
      result.command = matching::ModifyOrder{
          .id = load_le<OrderId>(p + offsetof(ModifyMsg, id)),
          .new_price = load_le<Price>(p + offsetof(ModifyMsg, new_price)),
          .new_qty = load_le<Qty>(p + offsetof(ModifyMsg, new_qty)),
      };
      break;
  }
  return result;
}

std::size_t encode(const matching::Command& command, SeqNum seq, std::span<std::byte> out) {
  return std::visit(
      [&](const auto& cmd) -> std::size_t {
        using T = std::decay_t<decltype(cmd)>;
        std::byte* p = out.data();
        if constexpr (std::is_same_v<T, matching::NewOrder>) {
          constexpr std::size_t size = sizeof(NewOrderMsg);
          if (out.size() < size) return 0;
          write_header(p, seq, static_cast<std::uint16_t>(size), MsgType::NewOrder);
          store_le(p + offsetof(NewOrderMsg, id), cmd.id);
          store_le(p + offsetof(NewOrderMsg, price), cmd.price);
          store_le(p + offsetof(NewOrderMsg, qty), cmd.qty);
          store_le(p + offsetof(NewOrderMsg, client), cmd.client);
          store_le(p + offsetof(NewOrderMsg, side), static_cast<std::uint8_t>(cmd.side));
          store_le(p + offsetof(NewOrderMsg, order_type), static_cast<std::uint8_t>(cmd.type));
          for (std::size_t i = 0; i < sizeof(NewOrderMsg::reserved); ++i) {
            p[offsetof(NewOrderMsg, reserved) + i] = std::byte{0};
          }
          return size;
        } else if constexpr (std::is_same_v<T, matching::CancelOrder>) {
          constexpr std::size_t size = sizeof(CancelMsg);
          if (out.size() < size) return 0;
          write_header(p, seq, static_cast<std::uint16_t>(size), MsgType::Cancel);
          store_le(p + offsetof(CancelMsg, id), cmd.id);
          return size;
        } else {
          static_assert(std::is_same_v<T, matching::ModifyOrder>);
          constexpr std::size_t size = sizeof(ModifyMsg);
          if (out.size() < size) return 0;
          write_header(p, seq, static_cast<std::uint16_t>(size), MsgType::Modify);
          store_le(p + offsetof(ModifyMsg, id), cmd.id);
          store_le(p + offsetof(ModifyMsg, new_price), cmd.new_price);
          store_le(p + offsetof(ModifyMsg, new_qty), cmd.new_qty);
          for (std::size_t i = 0; i < sizeof(ModifyMsg::reserved); ++i) {
            p[offsetof(ModifyMsg, reserved) + i] = std::byte{0};
          }
          return size;
        }
      },
      command);
}

}  // namespace lob::protocol
