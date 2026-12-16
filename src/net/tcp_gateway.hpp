#pragma once
// TCP order-entry gateway: sockets in, Commands out.

#include <cstddef>
#include <cstdint>
#include <memory>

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
  /// Listens on 0.0.0.0:`port`. Port 0 lets the OS pick a free port (see port()).
  /// Throws std::system_error if the socket cannot be set up.
  TcpGateway(std::uint16_t port, CommandSink& sink);
  ~TcpGateway();  ///< Closes the listening socket and every connection.
  TcpGateway(const TcpGateway&) = delete;
  TcpGateway& operator=(const TcpGateway&) = delete;

  /// Non-blocking. Accepts new connections, reads whatever bytes are available, and passes
  /// every COMPLETE message to the sink in arrival order. Partial messages stay buffered per
  /// connection. A sequence gap or Malformed message closes that connection.
  /// Returns the number of commands delivered.
  std::size_t poll();

  /// The port actually bound.
  [[nodiscard]] std::uint16_t port() const noexcept;

  /// Currently open client connections.
  [[nodiscard]] std::size_t connection_count() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace lob::net
