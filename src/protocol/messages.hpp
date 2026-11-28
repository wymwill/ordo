#pragma once
// Our binary wire format for order entry (client -> exchange).
//
// Rules: fixed-size little-endian messages, each starting with MsgHeader; explicit reserved
// bytes so there is no compiler padding; trivially copyable so they can be memcpy'd.
// Market-data messages (exchange -> clients) are added later.

#include <cstdint>
#include <type_traits>

#include "core/types.hpp"

namespace lob::protocol {

enum class MsgType : std::uint8_t {
  NewOrder = 1,
  Cancel = 2,
  Modify = 3,
};

struct MsgHeader {
  SeqNum seq;            ///< Per-connection, starts at 1, +1 per message. Gaps are errors.
  std::uint16_t length;  ///< Total message size in bytes, header included.
  MsgType type;
  std::uint8_t reserved[5];
};

struct NewOrderMsg {
  MsgHeader header;
  OrderId id;
  Price price;
  Qty qty;
  ClientId client;
  std::uint8_t side;        ///< 0 = Buy, 1 = Sell
  std::uint8_t order_type;  ///< matching::OrderType value
  std::uint8_t reserved[6];
};

struct CancelMsg {
  MsgHeader header;
  OrderId id;
};

struct ModifyMsg {
  MsgHeader header;
  OrderId id;
  Price new_price;
  Qty new_qty;
  std::uint8_t reserved[4];
};

// The layout IS the protocol: if one of these fails, the wire format changed.
static_assert(sizeof(MsgHeader) == 16);
static_assert(sizeof(NewOrderMsg) == 48);
static_assert(sizeof(CancelMsg) == 24);
static_assert(sizeof(ModifyMsg) == 40);
static_assert(std::is_trivially_copyable_v<NewOrderMsg> &&
              std::is_trivially_copyable_v<CancelMsg> && std::is_trivially_copyable_v<ModifyMsg>);

}  // namespace lob::protocol
