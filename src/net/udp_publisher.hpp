#pragma once
// UDP multicast market-data publisher.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace lob::net {

class UdpPublisher {
 public:
  /// Publishes to multicast `group` (e.g. "239.1.1.1") on `port`. Multicast datagrams use
  /// TTL 1 (stay on the local network) and loop back to receivers on this host. A unicast
  /// IPv4 address (e.g. "127.0.0.1") is also accepted. Throws std::invalid_argument for an
  /// address that is not dotted IPv4, std::system_error if the socket cannot be set up.
  UdpPublisher(std::string_view group, std::uint16_t port);
  ~UdpPublisher();
  UdpPublisher(const UdpPublisher&) = delete;
  UdpPublisher& operator=(const UdpPublisher&) = delete;

  /// Sends one datagram. Returns false if the kernel refused it (buffer full).
  bool publish(std::span<const std::byte> datagram);

 private:
  int fd_ = -1;
};

}  // namespace lob::net
