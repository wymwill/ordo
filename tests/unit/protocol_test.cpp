#include <doctest/doctest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <variant>
#include <vector>

#include "protocol/codec.hpp"
#include "protocol/market_data.hpp"
#include "protocol/messages.hpp"

using namespace lob;
using namespace lob::protocol;

namespace {

using Bytes = std::vector<std::byte>;

Bytes encode_to_vector(const matching::Command& command, SeqNum seq) {
  Bytes out(64);
  const std::size_t n = encode(command, seq, out);
  out.resize(n);
  return out;
}

void put_u8(Bytes& b, std::size_t off, std::uint8_t v) { b.at(off) = static_cast<std::byte>(v); }

const matching::NewOrder kNew{.id = 0x0102030405060708ULL,
                              .client = 0xA1B2C3D4U,
                              .side = Side::Sell,
                              .type = matching::OrderType::ImmediateOrCancel,
                              .price = 1'000'123,
                              .qty = 0x11223344U};
const matching::CancelOrder kCancel{.id = 42};
const matching::ModifyOrder kModify{.id = 7, .new_price = -5, .new_qty = 300};

}  // namespace

// messages.hpp static_asserts the sizes; this checks that the header comes first.
TEST_CASE("protocol: every message starts with its header") {
  CHECK(offsetof(NewOrderMsg, header) == 0);
  CHECK(offsetof(CancelMsg, header) == 0);
  CHECK(offsetof(ModifyMsg, header) == 0);
}

TEST_CASE("protocol: encode writes the exact little-endian wire layout") {
  const Bytes b = encode_to_vector(kNew, 0x1122334455667788ULL);
  REQUIRE(b.size() == sizeof(NewOrderMsg));
  // Header: seq, length, type, reserved.
  const std::array<std::uint8_t, 16> header{0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
                                            48,   0,    1,    0,    0,    0,    0,    0};
  for (std::size_t i = 0; i < header.size(); ++i) {
    CAPTURE(i);
    CHECK(b[i] == static_cast<std::byte>(header[i]));
  }
  // id at 16, least significant byte first.
  CHECK(b[16] == std::byte{0x08});
  CHECK(b[23] == std::byte{0x01});
  // price 1'000'123 = 0x000F42BB at 24.
  CHECK(b[24] == std::byte{0xBB});
  CHECK(b[25] == std::byte{0x42});
  CHECK(b[26] == std::byte{0x0F});
  CHECK(b[31] == std::byte{0x00});
  // qty at 32, client at 36, side at 40, order_type at 41, reserved zero.
  CHECK(b[32] == std::byte{0x44});
  CHECK(b[35] == std::byte{0x11});
  CHECK(b[36] == std::byte{0xD4});
  CHECK(b[39] == std::byte{0xA1});
  CHECK(b[40] == std::byte{1});
  CHECK(b[41] == std::byte{2});
  for (std::size_t i = 42; i < 48; ++i) CHECK(b[i] == std::byte{0});
}

TEST_CASE("protocol: negative prices are two's complement little-endian") {
  const Bytes b = encode_to_vector(kModify, 1);
  REQUIRE(b.size() == sizeof(ModifyMsg));
  for (std::size_t i = 24; i < 32; ++i)
    CHECK(b[i] == (i == 24 ? std::byte{0xFB} : std::byte{0xFF}));
}

TEST_CASE("protocol: round trip for every command type") {
  const std::array<matching::Command, 3> commands{kNew, kCancel, kModify};
  const std::array<std::size_t, 3> sizes{sizeof(NewOrderMsg), sizeof(CancelMsg), sizeof(ModifyMsg)};
  for (std::size_t i = 0; i < commands.size(); ++i) {
    CAPTURE(i);
    const Bytes b = encode_to_vector(commands[i], 100 + i);
    REQUIRE(b.size() == sizes[i]);
    const DecodeResult r = decode(b);
    REQUIRE(r.status == DecodeStatus::Ok);
    CHECK(r.consumed == sizes[i]);
    CHECK(r.seq == 100 + i);
    CHECK(r.command == commands[i]);
  }
}

TEST_CASE("protocol: round trip keeps every side, order type and extreme values") {
  for (const Side side : {Side::Buy, Side::Sell}) {
    for (const auto type :
         {matching::OrderType::Limit, matching::OrderType::Market,
          matching::OrderType::ImmediateOrCancel, matching::OrderType::FillOrKill}) {
      const matching::NewOrder order{.id = std::numeric_limits<OrderId>::max(),
                                     .client = std::numeric_limits<ClientId>::max(),
                                     .side = side,
                                     .type = type,
                                     .price = std::numeric_limits<Price>::min(),
                                     .qty = std::numeric_limits<Qty>::max()};
      const Bytes b = encode_to_vector(order, std::numeric_limits<SeqNum>::max());
      const DecodeResult r = decode(b);
      REQUIRE(r.status == DecodeStatus::Ok);
      CHECK(r.seq == std::numeric_limits<SeqNum>::max());
      CHECK(r.command == matching::Command{order});
    }
  }
}

TEST_CASE("protocol: encode returns 0 and writes nothing when the buffer is too small") {
  const std::array<matching::Command, 3> commands{kNew, kCancel, kModify};
  const std::array<std::size_t, 3> sizes{sizeof(NewOrderMsg), sizeof(CancelMsg), sizeof(ModifyMsg)};
  for (std::size_t i = 0; i < commands.size(); ++i) {
    CAPTURE(i);
    Bytes out(sizes[i] - 1, std::byte{0xEE});
    CHECK(encode(commands[i], 1, out) == 0);
    for (const std::byte x : out) CHECK(x == std::byte{0xEE});
    Bytes exact(sizes[i]);
    CHECK(encode(commands[i], 1, exact) == sizes[i]);
  }
  CHECK(encode(kCancel, 1, std::span<std::byte>{}) == 0);
}

TEST_CASE("protocol: decode needs a full message, one byte at a time") {
  for (const matching::Command& command :
       {matching::Command{kNew}, matching::Command{kCancel}, matching::Command{kModify}}) {
    const Bytes b = encode_to_vector(command, 9);
    for (std::size_t n = 0; n < b.size(); ++n) {
      CAPTURE(n);
      // A fresh copy of exactly n bytes, so ASan would catch a read past the span.
      const Bytes prefix(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n));
      const DecodeResult r = decode(prefix);
      CHECK(r.status == DecodeStatus::NeedMore);
      CHECK(r.consumed == 0);
    }
    CHECK(decode(b).status == DecodeStatus::Ok);
  }
}

TEST_CASE("protocol: decode reads only the first of several messages in a stream") {
  Bytes stream = encode_to_vector(kNew, 1);
  const Bytes second = encode_to_vector(kCancel, 2);
  const Bytes third = encode_to_vector(kModify, 3);
  stream.insert(stream.end(), second.begin(), second.end());
  stream.insert(stream.end(), third.begin(), third.end());
  stream.push_back(std::byte{0});  // start of a fourth, partial message

  std::span<const std::byte> rest{stream};
  const std::array<matching::Command, 3> expected{kNew, kCancel, kModify};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const DecodeResult r = decode(rest);
    REQUIRE(r.status == DecodeStatus::Ok);
    CHECK(r.seq == i + 1);
    CHECK(r.command == expected[i]);
    rest = rest.subspan(r.consumed);
  }
  CHECK(rest.size() == 1);
  CHECK(decode(rest).status == DecodeStatus::NeedMore);
}

TEST_CASE("protocol: malformed headers") {
  const Bytes good = encode_to_vector(kNew, 1);

  SUBCASE("unknown type") {
    for (const std::uint8_t type : {0, 4, 255}) {
      Bytes b = good;
      put_u8(b, 10, type);
      CHECK(decode(b).status == DecodeStatus::Malformed);
    }
  }
  SUBCASE("length does not match the type") {
    for (const std::uint16_t length : {0, 16, 24, 40, 47, 49, 0xFFFF}) {
      CAPTURE(length);
      Bytes b = good;
      put_u8(b, 8, static_cast<std::uint8_t>(length & 0xFF));
      put_u8(b, 9, static_cast<std::uint8_t>(length >> 8));
      CHECK(decode(b).status == DecodeStatus::Malformed);
    }
  }
  SUBCASE("nonzero header reserved byte") {
    for (std::size_t off = 11; off < 16; ++off) {
      Bytes b = good;
      put_u8(b, off, 1);
      CHECK(decode(b).status == DecodeStatus::Malformed);
    }
  }
  SUBCASE("a bad header is reported before the body arrives") {
    Bytes b(good.begin(), good.begin() + sizeof(MsgHeader));
    put_u8(b, 10, 9);
    CHECK(decode(b).status == DecodeStatus::Malformed);
  }
  SUBCASE("malformed results consume nothing") {
    Bytes b = good;
    put_u8(b, 10, 0);
    const DecodeResult r = decode(b);
    CHECK(r.status == DecodeStatus::Malformed);
    CHECK(r.consumed == 0);
  }
}

TEST_CASE("protocol: malformed fields") {
  SUBCASE("NewOrder side out of range") {
    Bytes b = encode_to_vector(kNew, 1);
    put_u8(b, offsetof(NewOrderMsg, side), 2);
    CHECK(decode(b).status == DecodeStatus::Malformed);
  }
  SUBCASE("NewOrder order type out of range") {
    Bytes b = encode_to_vector(kNew, 1);
    put_u8(b, offsetof(NewOrderMsg, order_type), 4);
    CHECK(decode(b).status == DecodeStatus::Malformed);
  }
  SUBCASE("NewOrder nonzero reserved byte") {
    for (std::size_t off = offsetof(NewOrderMsg, reserved); off < sizeof(NewOrderMsg); ++off) {
      Bytes b = encode_to_vector(kNew, 1);
      put_u8(b, off, 0x80);
      CHECK(decode(b).status == DecodeStatus::Malformed);
    }
  }
  SUBCASE("Modify nonzero reserved byte") {
    for (std::size_t off = offsetof(ModifyMsg, reserved); off < sizeof(ModifyMsg); ++off) {
      Bytes b = encode_to_vector(kModify, 1);
      put_u8(b, off, 1);
      CHECK(decode(b).status == DecodeStatus::Malformed);
    }
  }
}

TEST_CASE("protocol: business values pass through for the engine to judge") {
  // Zero qty and non-positive prices are valid on the wire; the engine rejects them.
  const matching::NewOrder order{.id = 1, .side = Side::Buy, .price = 0, .qty = 0};
  const DecodeResult r = decode(encode_to_vector(order, 0));
  REQUIRE(r.status == DecodeStatus::Ok);
  CHECK(r.command == matching::Command{order});
}

TEST_CASE("protocol: decode agrees with the struct layout on this host") {
  // The structs document the wire format; on a little-endian host memcpy gives the same bytes.
  if constexpr (std::endian::native == std::endian::little) {
    NewOrderMsg msg{};
    msg.header.seq = 5;
    msg.header.length = sizeof(NewOrderMsg);
    msg.header.type = MsgType::NewOrder;
    msg.id = kNew.id;
    msg.price = kNew.price;
    msg.qty = kNew.qty;
    msg.client = kNew.client;
    msg.side = 1;
    msg.order_type = 2;
    std::array<std::byte, sizeof(NewOrderMsg)> raw{};
    std::memcpy(raw.data(), &msg, sizeof(msg));
    CHECK(Bytes(raw.begin(), raw.end()) == encode_to_vector(kNew, 5));
  }
}

// ---- market data --------------------------------------------------------------------------------

namespace {

const matching::Trade kTrade{.aggressor_id = 0x0102030405060708ULL,
                             .resting_id = 0x1112131415161718ULL,
                             .aggressor_side = Side::Sell,
                             .price = -3,
                             .qty = 0xA1B2C3D4U};
const matching::LevelUpdate kLevel{.side = Side::Buy, .price = 1'000'123, .total_qty = 1ULL << 40};

Bytes encode_md(const MdEvent& event, SeqNum seq) {
  Bytes out(kMaxMdMessageSize);
  const std::size_t n = encode_market_data(event, seq, out);
  out.resize(n);
  return out;
}

}  // namespace

TEST_CASE("market data: encode writes the exact little-endian wire layout") {
  const Bytes trade = encode_md(kTrade, 0x0A0B);
  REQUIRE(trade.size() == sizeof(TradeMsg));
  CHECK(trade[0] == std::byte{0x0B});
  CHECK(trade[1] == std::byte{0x0A});
  CHECK(trade[8] == std::byte{48});
  CHECK(trade[10] == std::byte{1});
  CHECK(trade[16] == std::byte{0x08});
  CHECK(trade[23] == std::byte{0x01});
  CHECK(trade[24] == std::byte{0x18});
  CHECK(trade[32] == std::byte{0xFD});  // -3 in two's complement
  CHECK(trade[39] == std::byte{0xFF});
  CHECK(trade[40] == std::byte{0xD4});
  CHECK(trade[44] == std::byte{1});
  for (std::size_t i = 45; i < 48; ++i) CHECK(trade[i] == std::byte{0});

  const Bytes level = encode_md(kLevel, 1);
  REQUIRE(level.size() == sizeof(LevelUpdateMsg));
  CHECK(level[8] == std::byte{40});
  CHECK(level[10] == std::byte{2});
  CHECK(level[29] == std::byte{0x01});  // bit 40 of total_qty
  CHECK(level[32] == std::byte{0});
  for (std::size_t i = 33; i < 40; ++i) CHECK(level[i] == std::byte{0});
}

TEST_CASE("market data: round trip for both message types") {
  for (const MdEvent& event : {MdEvent{kTrade}, MdEvent{kLevel}}) {
    const Bytes wire = encode_md(event, 77);
    const MdDecodeResult r = decode_market_data(wire);
    REQUIRE(r.status == DecodeStatus::Ok);
    CHECK(r.seq == 77);
    CHECK(r.consumed == wire.size());
    CHECK(r.event == event);
  }
}

TEST_CASE("market data: encode returns 0 when the buffer is too small") {
  Bytes out(sizeof(TradeMsg) - 1, std::byte{0xEE});
  CHECK(encode_market_data(kTrade, 1, out) == 0);
  for (const std::byte b : out) CHECK(b == std::byte{0xEE});
  Bytes small(sizeof(LevelUpdateMsg) - 1);
  CHECK(encode_market_data(kLevel, 1, small) == 0);
}

TEST_CASE("market data: decode needs the whole message") {
  const Bytes wire = encode_md(kTrade, 5);
  for (std::size_t n = 0; n < wire.size(); ++n) {
    const MdDecodeResult r = decode_market_data(std::span(wire).first(n));
    CHECK(r.status == DecodeStatus::NeedMore);
    CHECK(r.consumed == 0);
  }
}

TEST_CASE("market data: malformed messages") {
  const Bytes good_trade = encode_md(kTrade, 1);
  const Bytes good_level = encode_md(kLevel, 1);
  auto check_malformed = [](Bytes b) {
    CHECK(decode_market_data(b).status == DecodeStatus::Malformed);
  };
  {
    Bytes b = good_trade;
    put_u8(b, 10, 0);  // unknown type
    check_malformed(b);
    put_u8(b, 10, 3);
    check_malformed(b);
  }
  {
    Bytes b = good_trade;
    put_u8(b, 8, 40);  // length of the other type
    check_malformed(b);
  }
  {
    Bytes b = good_level;
    put_u8(b, 15, 1);  // header reserved
    check_malformed(b);
  }
  {
    Bytes b = good_trade;
    put_u8(b, 44, 2);  // side
    check_malformed(b);
  }
  {
    Bytes b = good_trade;
    put_u8(b, 47, 1);  // body reserved
    check_malformed(b);
  }
  {
    Bytes b = good_level;
    put_u8(b, 32, 9);  // side
    check_malformed(b);
  }
  {
    Bytes b = good_level;
    put_u8(b, 39, 1);  // body reserved
    check_malformed(b);
  }
}
