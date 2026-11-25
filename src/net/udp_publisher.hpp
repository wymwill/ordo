#pragma once
// UDP multicast market-data publisher (M7). Every datagram carries a sequence number so
// receivers can detect gaps and recover from a snapshot.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace lob::net {

class UdpPublisher {
 public:
  /// Publishes to multicast `group` (e.g. "239.1.1.1") on `port`.
  UdpPublisher(std::string_view group, std::uint16_t port);

  /// Sends one datagram. Returns false if the kernel refused it (buffer full).
  bool publish(std::span<const std::byte> datagram);
};

}  // namespace lob::net
