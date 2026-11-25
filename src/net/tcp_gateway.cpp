#include "net/tcp_gateway.hpp"

namespace lob::net {

TcpGateway::TcpGateway(std::uint16_t /*port*/, CommandSink& /*sink*/) {
  // TODO(me) M7
}

std::size_t TcpGateway::poll() {
  return 0;  // TODO(me) M7
}

}  // namespace lob::net
