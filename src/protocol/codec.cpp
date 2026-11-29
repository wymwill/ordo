#include "protocol/codec.hpp"

namespace lob::protocol {

DecodeResult decode(std::span<const std::byte> /*bytes*/) {
  DecodeResult result;
  result.status = DecodeStatus::NeedMore;  // TODO
  return result;
}

std::size_t encode(const matching::Command& /*command*/, SeqNum /*seq*/,
                   std::span<std::byte> /*out*/) {
  return 0;  // TODO
}

}  // namespace lob::protocol
