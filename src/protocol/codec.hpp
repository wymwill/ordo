#pragma once
// Bytes <-> Commands. Used by the gateway (decode), test clients (encode) and fuzzers.

#include <cstddef>
#include <cstdint>
#include <span>

#include "matching/commands.hpp"
#include "protocol/messages.hpp"

namespace lob::protocol {

enum class DecodeStatus : std::uint8_t {
  Ok,         ///< One message decoded; `consumed` bytes may be dropped.
  NeedMore,   ///< Not a full message yet (TCP partial read); keep the bytes, read more.
  Malformed,  ///< Unknown type, wrong length or bad field value; drop the connection.
};

struct DecodeResult {
  DecodeStatus status{};
  matching::Command command{};
  SeqNum seq{};
  std::size_t consumed{};  ///< Bytes used when Ok, otherwise 0.
};

/// Decodes the FIRST message at the front of `bytes`. Never reads past bytes.size().
/// Rules, checked in this order:
///   * fewer than sizeof(MsgHeader) bytes -> NeedMore
///   * unknown type, `length` != the type's size, or nonzero header reserved bytes -> Malformed
///   * fewer than `length` bytes -> NeedMore
///   * NewOrder: side not 0/1, order_type not a matching::OrderType, or nonzero reserved bytes;
///     Modify: nonzero reserved bytes -> Malformed
///   * otherwise Ok with `consumed` = `length`.
/// Sequence gaps and business rules (qty, price, ids) are checked by the caller and the engine.
[[nodiscard]] DecodeResult decode(std::span<const std::byte> bytes);

/// Encodes `command` with sequence number `seq` into `out`.
/// Returns bytes written, or 0 if `out` is too small.
[[nodiscard]] std::size_t encode(const matching::Command& command, SeqNum seq,
                                 std::span<std::byte> out);

}  // namespace lob::protocol
