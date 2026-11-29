#include "feed/lobster.hpp"

#include <array>
#include <charconv>
#include <cstdint>

namespace lob::feed {

namespace {

constexpr std::size_t kFields = 6;

template <class T>
bool parse_number(std::string_view text, T& value) {
  if (text.empty()) return false;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  return ec == std::errc{} && ptr == text.data() + text.size();
}

bool split(std::string_view line, std::array<std::string_view, kFields>& fields) {
  std::size_t count = 0;
  while (true) {
    const std::size_t comma = line.find(',');
    if (count == kFields) return false;
    fields[count++] = line.substr(0, comma);
    if (comma == std::string_view::npos) break;
    line.remove_prefix(comma + 1);
  }
  return count == kFields;
}

}  // namespace

ParseStatus parse_lobster_line(std::string_view line, FeedEvent& out) {
  if (!line.empty() && line.back() == '\r') line.remove_suffix(1);

  std::array<std::string_view, kFields> f{};
  if (!split(line, f) || f[0].empty()) return ParseStatus::Malformed;

  int type = 0;
  OrderId id = 0;
  Qty size = 0;
  Price price = 0;
  int direction = 0;
  if (!parse_number(f[1], type) || !parse_number(f[2], id) || !parse_number(f[3], size) ||
      !parse_number(f[4], price) || !parse_number(f[5], direction)) {
    return ParseStatus::Malformed;
  }
  if (direction != 1 && direction != -1) return ParseStatus::Malformed;
  const Side side = direction == 1 ? Side::Buy : Side::Sell;

  switch (type) {
    case 1:
      out = FeedAdd{.id = id, .side = side, .price = price, .qty = size};
      return ParseStatus::Ok;
    case 2:
      out = FeedReduce{.id = id, .qty = size, .is_execution = false, .side = side, .price = price};
      return ParseStatus::Ok;
    case 3:
      out = FeedDelete{.id = id, .qty = size, .side = side, .price = price};
      return ParseStatus::Ok;
    case 4:
      out = FeedReduce{.id = id, .qty = size, .is_execution = true, .side = side, .price = price};
      return ParseStatus::Ok;
    case 5:
    case 6:
    case 7:
      return ParseStatus::Ignored;
    default:
      return ParseStatus::Malformed;
  }
}

}  // namespace lob::feed
