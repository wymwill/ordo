#pragma once
// The exchange process as three threads joined by lock-free SPSC rings:
//
//   TCP gateway thread --commands--> matching thread --market data--> UDP publisher thread
//
// Each thread owns its stage exclusively (sockets, engine, publisher), so nothing on the path
// takes a lock and the rings are the only shared state.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace lob::exchange {

/// What a thread does when it finds no work: spin (lowest latency, burns a core) or yield its
/// time slice (for shared machines and tests).
enum class IdlePolicy : std::uint8_t { Spin, Yield };

struct ExchangeConfig {
  std::uint16_t order_port = 0;          ///< TCP order entry; 0 lets the OS pick (see order_port())
  std::string md_address = "239.1.1.1";  ///< market-data destination: multicast group or unicast
  std::uint16_t md_port = 31001;
  std::size_t ring_capacity = 1 << 16;  ///< slots in each ring, a power of two
  int gateway_cpu = -1;                 ///< core for each thread; -1 = not pinned
  int matching_cpu = -1;
  int publisher_cpu = -1;
  IdlePolicy idle = IdlePolicy::Spin;
};

/// Counters, each written by one thread and readable at any time.
struct ExchangeStats {
  std::uint64_t commands = 0;          ///< commands applied by the matching engine
  std::uint64_t md_messages = 0;       ///< market-data datagrams sent
  std::uint64_t publish_failures = 0;  ///< datagrams the kernel refused (dropped, not retried)
  unsigned pinned_threads = 0;         ///< threads bound to a core (always 0 on macOS)
};

class Exchange {
 public:
  /// Opens the order-entry listener and the market-data socket; starts no thread. Throws
  /// std::system_error / std::invalid_argument as TcpGateway and UdpPublisher do, and
  /// std::invalid_argument if ring_capacity is not a power of two.
  explicit Exchange(const ExchangeConfig& config);
  ~Exchange();  ///< stop()
  Exchange(const Exchange&) = delete;
  Exchange& operator=(const Exchange&) = delete;

  /// Starts the three threads. Throws std::logic_error if called more than once.
  void start();

  /// Stops reading the sockets, then lets the matching and publisher threads drain: every
  /// command read before stop() is matched and its market data sent. Joins all threads.
  /// Idempotent; does nothing if start() was never called.
  void stop();

  /// The TCP port clients connect to.
  [[nodiscard]] std::uint16_t order_port() const noexcept;

  [[nodiscard]] ExchangeStats stats() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace lob::exchange
