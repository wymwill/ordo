#pragma once
// Public market-data messages (trades and price-level updates): fixed size, little-endian,
// one message per datagram. Sequence numbers let receivers detect lost datagrams.

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <variant>

#include "core/types.hpp"
#include "matching/events.hpp"
#include "protocol/codec.hpp"

namespace lob::protocol {

enum class MdType : std::uint8_t {
  Trade = 1,
  LevelUpdate = 2,
};

struct MdHeader {
  SeqNum seq;            ///< Per-feed, starts at 1, +1 per message.
  std::uint16_t length;  ///< Total message size in bytes, header included.
  MdType type;
  std::uint8_t reserved[5];
};

struct TradeMsg {
  MdHeader header;
  OrderId aggressor_id;
  OrderId resting_id;
  Price price;
  Qty qty;
  std::uint8_t aggressor_side;  ///< 0 = Buy, 1 = Sell
  std::uint8_t reserved[3];
};

struct LevelUpdateMsg {
  MdHeader header;
  Price price;
  std::uint64_t total_qty;  ///< 0 = the level is gone
  std::uint8_t side;        ///< 0 = Buy, 1 = Sell
  std::uint8_t reserved[7];
};

static_assert(sizeof(MdHeader) == 16);
static_assert(sizeof(TradeMsg) == 48);
static_assert(sizeof(LevelUpdateMsg) == 40);
static_assert(std::is_trivially_copyable_v<TradeMsg> &&
              std::is_trivially_copyable_v<LevelUpdateMsg>);

/// The engine events that are public market data.
using MdEvent = std::variant<matching::Trade, matching::LevelUpdate>;

/// Largest market-data message; a buffer this size fits any of them.
inline constexpr std::size_t kMaxMdMessageSize = sizeof(TradeMsg);

struct MdDecodeResult {
  DecodeStatus status{};
  MdEvent event{};
  SeqNum seq{};
  std::size_t consumed{};  ///< Bytes used when Ok, otherwise 0.
};

/// Encodes `event` with sequence number `seq` into `out`. Returns bytes written, or 0 if `out`
/// is too small. Reserved bytes are written as zero.
[[nodiscard]] std::size_t encode_market_data(const MdEvent& event, SeqNum seq,
                                             std::span<std::byte> out);

/// Decodes the first message at the front of `bytes`, never reading past bytes.size().
/// Same rules as decode(): short header -> NeedMore; unknown type, wrong length or nonzero
/// header reserved bytes -> Malformed; short body -> NeedMore; side not 0/1 or nonzero body
/// reserved bytes -> Malformed; otherwise Ok.
[[nodiscard]] MdDecodeResult decode_market_data(std::span<const std::byte> bytes);

}  // namespace lob::protocol
