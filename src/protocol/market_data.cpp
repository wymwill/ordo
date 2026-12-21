#include "protocol/market_data.hpp"

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <variant>

#include "protocol/endian.hpp"

namespace lob::protocol {
namespace {

using detail::all_zero;
using detail::load_le;
using detail::store_le;
using detail::zero;

static_assert(offsetof(MdHeader, seq) == 0);
static_assert(offsetof(MdHeader, length) == 8);
static_assert(offsetof(MdHeader, type) == 10);
static_assert(offsetof(MdHeader, reserved) == 11);
static_assert(offsetof(TradeMsg, aggressor_id) == 16);
static_assert(offsetof(TradeMsg, resting_id) == 24);
static_assert(offsetof(TradeMsg, price) == 32);
static_assert(offsetof(TradeMsg, qty) == 40);
static_assert(offsetof(TradeMsg, aggressor_side) == 44);
static_assert(offsetof(TradeMsg, reserved) == 45);
static_assert(offsetof(LevelUpdateMsg, price) == 16);
static_assert(offsetof(LevelUpdateMsg, total_qty) == 24);
static_assert(offsetof(LevelUpdateMsg, side) == 32);
static_assert(offsetof(LevelUpdateMsg, reserved) == 33);

void write_header(std::byte* p, SeqNum seq, std::size_t length, MdType type) noexcept {
  store_le(p + offsetof(MdHeader, seq), seq);
  store_le(p + offsetof(MdHeader, length), static_cast<std::uint16_t>(length));
  store_le(p + offsetof(MdHeader, type), static_cast<std::uint8_t>(type));
  zero(p + offsetof(MdHeader, reserved), sizeof(MdHeader::reserved));
}

[[nodiscard]] constexpr std::size_t message_size(MdType type) noexcept {
  switch (type) {
    case MdType::Trade:
      return sizeof(TradeMsg);
    case MdType::LevelUpdate:
      return sizeof(LevelUpdateMsg);
  }
  return 0;
}

[[nodiscard]] MdDecodeResult malformed() noexcept { return {.status = DecodeStatus::Malformed}; }

[[nodiscard]] bool valid_side(std::uint8_t side) noexcept {
  return side <= static_cast<std::uint8_t>(Side::Sell);
}

}  // namespace

std::size_t encode_market_data(const MdEvent& event, SeqNum seq, std::span<std::byte> out) {
  return std::visit(
      [&](const auto& e) -> std::size_t {
        using T = std::decay_t<decltype(e)>;
        std::byte* p = out.data();
        if constexpr (std::is_same_v<T, matching::Trade>) {
          constexpr std::size_t size = sizeof(TradeMsg);
          if (out.size() < size) return 0;
          write_header(p, seq, size, MdType::Trade);
          store_le(p + offsetof(TradeMsg, aggressor_id), e.aggressor_id);
          store_le(p + offsetof(TradeMsg, resting_id), e.resting_id);
          store_le(p + offsetof(TradeMsg, price), e.price);
          store_le(p + offsetof(TradeMsg, qty), e.qty);
          store_le(p + offsetof(TradeMsg, aggressor_side),
                   static_cast<std::uint8_t>(e.aggressor_side));
          zero(p + offsetof(TradeMsg, reserved), sizeof(TradeMsg::reserved));
          return size;
        } else {
          static_assert(std::is_same_v<T, matching::LevelUpdate>);
          constexpr std::size_t size = sizeof(LevelUpdateMsg);
          if (out.size() < size) return 0;
          write_header(p, seq, size, MdType::LevelUpdate);
          store_le(p + offsetof(LevelUpdateMsg, price), e.price);
          store_le(p + offsetof(LevelUpdateMsg, total_qty), e.total_qty);
          store_le(p + offsetof(LevelUpdateMsg, side), static_cast<std::uint8_t>(e.side));
          zero(p + offsetof(LevelUpdateMsg, reserved), sizeof(LevelUpdateMsg::reserved));
          return size;
        }
      },
      event);
}

MdDecodeResult decode_market_data(std::span<const std::byte> bytes) {
  if (bytes.size() < sizeof(MdHeader)) return {.status = DecodeStatus::NeedMore};

  const std::byte* p = bytes.data();
  const auto seq = load_le<SeqNum>(p + offsetof(MdHeader, seq));
  const auto length = load_le<std::uint16_t>(p + offsetof(MdHeader, length));
  const auto type = static_cast<MdType>(load_le<std::uint8_t>(p + offsetof(MdHeader, type)));

  const std::size_t expected = message_size(type);
  if (expected == 0 || length != expected) return malformed();
  if (!all_zero(p + offsetof(MdHeader, reserved), sizeof(MdHeader::reserved))) return malformed();
  if (bytes.size() < expected) return {.status = DecodeStatus::NeedMore};

  MdDecodeResult result{.status = DecodeStatus::Ok, .seq = seq, .consumed = expected};
  if (type == MdType::Trade) {
    const auto side = load_le<std::uint8_t>(p + offsetof(TradeMsg, aggressor_side));
    if (!valid_side(side)) return malformed();
    if (!all_zero(p + offsetof(TradeMsg, reserved), sizeof(TradeMsg::reserved))) {
      return malformed();
    }
    result.event = matching::Trade{
        .aggressor_id = load_le<OrderId>(p + offsetof(TradeMsg, aggressor_id)),
        .resting_id = load_le<OrderId>(p + offsetof(TradeMsg, resting_id)),
        .aggressor_side = static_cast<Side>(side),
        .price = load_le<Price>(p + offsetof(TradeMsg, price)),
        .qty = load_le<Qty>(p + offsetof(TradeMsg, qty)),
    };
  } else {
    const auto side = load_le<std::uint8_t>(p + offsetof(LevelUpdateMsg, side));
    if (!valid_side(side)) return malformed();
    if (!all_zero(p + offsetof(LevelUpdateMsg, reserved), sizeof(LevelUpdateMsg::reserved))) {
      return malformed();
    }
    result.event = matching::LevelUpdate{
        .side = static_cast<Side>(side),
        .price = load_le<Price>(p + offsetof(LevelUpdateMsg, price)),
        .total_qty = load_le<std::uint64_t>(p + offsetof(LevelUpdateMsg, total_qty)),
    };
  }
  return result;
}

}  // namespace lob::protocol
