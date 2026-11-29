#include "net/udp_publisher.hpp"

namespace lob::net {

UdpPublisher::UdpPublisher(std::string_view /*group*/, std::uint16_t /*port*/) {
  // TODO
}

bool UdpPublisher::publish(std::span<const std::byte> /*datagram*/) {
  return false;  // TODO
}

}  // namespace lob::net
