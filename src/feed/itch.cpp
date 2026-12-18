#include "feed/itch.hpp"

#include <array>
#include <type_traits>

namespace lob::feed {
namespace {

/// Big-endian unsigned load; compiles to one unaligned load and a byte swap.
template <typename T>
[[nodiscard]] T load_be(const std::byte* p) noexcept {
  static_assert(std::is_unsigned_v<T>);
  T value = 0;
  for (std::size_t i = 0; i < sizeof(T); ++i) {
    value |= static_cast<T>(static_cast<T>(p[i]) << (8 * (sizeof(T) - 1 - i)));
  }
  return value;
}

/// Length of each message type in bytes, indexed by type code. 0: not in the specification.
constexpr auto kLengths = [] {
  std::array<std::uint8_t, 256> lengths{};
  // Messages that change the displayed book.
  lengths['A'] = 36;  // add order
  lengths['F'] = 40;  // add order with market participant id
  lengths['E'] = 31;  // order executed
  lengths['C'] = 36;  // order executed with price
  lengths['X'] = 23;  // order cancel
  lengths['D'] = 19;  // order delete
  lengths['U'] = 35;  // order replace
  // Messages that do not.
  lengths['S'] = 12;  // system event
  lengths['R'] = 39;  // stock directory
  lengths['H'] = 25;  // stock trading action
  lengths['Y'] = 20;  // short sale price test restriction
  lengths['L'] = 26;  // market participant position
  lengths['V'] = 35;  // market-wide circuit breaker levels
  lengths['W'] = 12;  // market-wide circuit breaker status
  lengths['K'] = 28;  // IPO quoting period
  lengths['J'] = 35;  // limit up / limit down auction collar
  lengths['h'] = 21;  // operational halt
  lengths['P'] = 44;  // trade against a hidden order
  lengths['Q'] = 40;  // cross trade
  lengths['B'] = 19;  // broken trade
  lengths['I'] = 50;  // net order imbalance
  lengths['N'] = 20;  // retail price improvement
  lengths['O'] = 48;  // direct listing price discovery
  return lengths;
}();

// Field offsets. Every message starts with type (0), stock locate (1), tracking number (3) and
// timestamp (5); all book messages continue with an order reference number.
constexpr std::size_t kLocate = 1;
constexpr std::size_t kOrderId = 11;
constexpr std::size_t kAddSide = 19;
constexpr std::size_t kAddQty = 20;
constexpr std::size_t kAddPrice = 32;
constexpr std::size_t kReduceQty = 19;
constexpr std::size_t kReplaceNewId = 19;
constexpr std::size_t kReplaceQty = 27;
constexpr std::size_t kReplacePrice = 31;

}  // namespace

ParseStatus parse_itch_message(std::span<const std::byte> message, FeedEvent& out,
                               std::uint16_t& stock_locate) {
  if (message.empty()) return ParseStatus::Malformed;
  const std::byte* const p = message.data();
  const auto type = static_cast<unsigned char>(p[0]);
  const std::size_t length = kLengths[type];
  if (length == 0 || message.size() < length) return ParseStatus::Malformed;

  ParseStatus status = ParseStatus::Ok;
  switch (type) {
    case 'A':
    case 'F': {
      const auto side = static_cast<char>(p[kAddSide]);
      if (side != 'B' && side != 'S') return ParseStatus::Malformed;
      out = FeedAdd{.id = load_be<std::uint64_t>(p + kOrderId),
                    .side = side == 'B' ? Side::Buy : Side::Sell,
                    .price = load_be<std::uint32_t>(p + kAddPrice),
                    .qty = load_be<std::uint32_t>(p + kAddQty)};
      break;
    }
    case 'E':
    case 'C':
    case 'X':
      out = FeedReduce{.id = load_be<std::uint64_t>(p + kOrderId),
                       .qty = load_be<std::uint32_t>(p + kReduceQty),
                       .is_execution = type != 'X'};
      break;
    case 'D':
      out = FeedDelete{.id = load_be<std::uint64_t>(p + kOrderId)};
      break;
    case 'U':
      out = FeedReplace{.old_id = load_be<std::uint64_t>(p + kOrderId),
                        .new_id = load_be<std::uint64_t>(p + kReplaceNewId),
                        .price = load_be<std::uint32_t>(p + kReplacePrice),
                        .qty = load_be<std::uint32_t>(p + kReplaceQty)};
      break;
    default:
      status = ParseStatus::Ignored;
      break;
  }
  stock_locate = load_be<std::uint16_t>(p + kLocate);
  return status;
}

}  // namespace lob::feed
