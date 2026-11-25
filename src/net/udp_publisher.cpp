#include "net/udp_publisher.hpp"

namespace lob::net {

UdpPublisher::UdpPublisher(std::string_view /*group*/, std::uint16_t /*port*/) {
  // TODO(me) M7
}

bool UdpPublisher::publish(std::span<const std::byte> /*datagram*/) {
  return false;  // TODO(me) M7
}

}  // namespace lob::net
