#pragma once
// TCP order-entry gateway (M7): sockets in, Commands out.

#include <cstddef>
#include <cstdint>

#include "matching/commands.hpp"

namespace lob::net {

/// Receives decoded commands from the gateway (in the exchange: risk -> journal -> engine).
class CommandSink {
 public:
  virtual ~CommandSink() = default;
  virtual void on_command(const matching::Command& command) = 0;
};

class TcpGateway {
 public:
  /// Listens on 0.0.0.0:`port`.
  TcpGateway(std::uint16_t port, CommandSink& sink);

  /// Non-blocking. Accepts new connections, reads whatever bytes are available, and passes
  /// every COMPLETE message to the sink in arrival order. Partial messages stay buffered per
  /// connection. A sequence gap or Malformed message closes that connection.
  /// Returns the number of commands delivered.
  std::size_t poll();
};

}  // namespace lob::net
