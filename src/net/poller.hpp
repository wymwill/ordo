#pragma once
// Readiness notification for non-blocking sockets: kqueue on macOS/BSD, epoll on Linux.
// Level-triggered: a socket stays ready until it has been read to EAGAIN.

#include <array>
#include <cstddef>
#include <span>

#if defined(__APPLE__) || defined(__FreeBSD__)
#include <sys/event.h>
#define LOB_POLLER_KQUEUE 1
#elif defined(__linux__)
#include <sys/epoll.h>
#define LOB_POLLER_EPOLL 1
#else
#error "Poller needs kqueue or epoll"
#endif

namespace lob::net {

class Poller {
 public:
  static constexpr std::size_t kMaxEvents = 64;

  Poller();  ///< Throws std::system_error if the kernel object cannot be created.
  ~Poller();
  Poller(const Poller&) = delete;
  Poller& operator=(const Poller&) = delete;

  /// Watches `fd` for readability (also reported on EOF and errors). Throws std::system_error.
  void add(int fd);

  /// Stops watching `fd`. Call before close(); unknown fds are ignored.
  void remove(int fd) noexcept;

  /// Waits up to `timeout_ms` (0 = do not block, -1 = forever) and returns the ready fds,
  /// at most kMaxEvents. The span is valid until the next call.
  std::span<const int> wait(int timeout_ms);

 private:
#if LOB_POLLER_KQUEUE
  using Event = struct kevent;
#else
  using Event = epoll_event;
#endif
  int fd_ = -1;
  std::array<Event, kMaxEvents> events_{};
  std::array<int, kMaxEvents> ready_{};
};

}  // namespace lob::net
