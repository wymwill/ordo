#include "net/poller.hpp"

#include <unistd.h>

#include <cerrno>
#include <system_error>

#if LOB_POLLER_KQUEUE
#include <ctime>
#endif

namespace lob::net {
namespace {

[[noreturn]] void throw_errno(const char* what) {
  throw std::system_error(errno, std::generic_category(), what);
}

}  // namespace

#if LOB_POLLER_KQUEUE

Poller::Poller() : fd_(::kqueue()) {
  if (fd_ < 0) throw_errno("kqueue");
}

void Poller::add(int fd) {
  struct kevent change;  // EV_SET fills every field
  EV_SET(&change, fd, EVFILT_READ, EV_ADD, 0, 0, nullptr);
  if (::kevent(fd_, &change, 1, nullptr, 0, nullptr) < 0) throw_errno("kevent add");
}

void Poller::remove(int fd) noexcept {
  struct kevent change;  // EV_SET fills every field
  EV_SET(&change, fd, EVFILT_READ, EV_DELETE, 0, 0, nullptr);
  (void)::kevent(fd_, &change, 1, nullptr, 0, nullptr);
}

std::span<const int> Poller::wait(int timeout_ms) {
  timespec ts{};
  timespec* timeout = nullptr;
  if (timeout_ms >= 0) {
    ts.tv_sec = timeout_ms / 1000;
    ts.tv_nsec = static_cast<long>(timeout_ms % 1000) * 1'000'000L;
    timeout = &ts;
  }
  const int n =
      ::kevent(fd_, nullptr, 0, events_.data(), static_cast<int>(events_.size()), timeout);
  if (n < 0) {
    if (errno == EINTR) return {};
    throw_errno("kevent wait");
  }
  for (int i = 0; i < n; ++i)
    ready_[static_cast<std::size_t>(i)] =
        static_cast<int>(events_[static_cast<std::size_t>(i)].ident);
  return {ready_.data(), static_cast<std::size_t>(n)};
}

#else  // epoll

Poller::Poller() : fd_(::epoll_create1(EPOLL_CLOEXEC)) {
  if (fd_ < 0) throw_errno("epoll_create1");
}

void Poller::add(int fd) {
  epoll_event ev{};
  ev.events = EPOLLIN;
  ev.data.fd = fd;
  if (::epoll_ctl(fd_, EPOLL_CTL_ADD, fd, &ev) < 0) throw_errno("epoll_ctl add");
}

void Poller::remove(int fd) noexcept { (void)::epoll_ctl(fd_, EPOLL_CTL_DEL, fd, nullptr); }

std::span<const int> Poller::wait(int timeout_ms) {
  const int n = ::epoll_wait(fd_, events_.data(), static_cast<int>(events_.size()), timeout_ms);
  if (n < 0) {
    if (errno == EINTR) return {};
    throw_errno("epoll_wait");
  }
  for (int i = 0; i < n; ++i)
    ready_[static_cast<std::size_t>(i)] = events_[static_cast<std::size_t>(i)].data.fd;
  return {ready_.data(), static_cast<std::size_t>(n)};
}

#endif

Poller::~Poller() {
  if (fd_ >= 0) ::close(fd_);
}

}  // namespace lob::net
