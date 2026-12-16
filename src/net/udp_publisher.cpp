#include "net/udp_publisher.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <stdexcept>
#include <string>
#include <system_error>

namespace lob::net {
namespace {

// A failed send must return false, never raise SIGPIPE.
#if defined(MSG_NOSIGNAL)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

[[noreturn]] void throw_errno(int fd, const char* what) {
  const int err = errno;
  if (fd >= 0) ::close(fd);
  throw std::system_error(err, std::generic_category(), what);
}

}  // namespace

UdpPublisher::UdpPublisher(std::string_view group, std::uint16_t port) {
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  const std::string text(group);
  if (::inet_pton(AF_INET, text.c_str(), &addr.sin_addr) != 1) {
    throw std::invalid_argument("UdpPublisher: not an IPv4 address: " + text);
  }

  const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) throw_errno(fd, "socket");
  const int flags = ::fcntl(fd, F_GETFL, 0);
  if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) throw_errno(fd, "fcntl");

#if defined(SO_NOSIGPIPE)
  const int one = 1;
  if (::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one)) < 0) {
    throw_errno(fd, "SO_NOSIGPIPE");
  }
#endif
  if (IN_MULTICAST(ntohl(addr.sin_addr.s_addr))) {
    const unsigned char ttl = 1;
    const unsigned char loop = 1;
    if (::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl)) < 0) {
      throw_errno(fd, "IP_MULTICAST_TTL");
    }
    if (::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop)) < 0) {
      throw_errno(fd, "IP_MULTICAST_LOOP");
    }
  }
  // A connected UDP socket fixes the destination, so publish() is a plain send().
  if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
    throw_errno(fd, "connect");
  }
  fd_ = fd;
}

UdpPublisher::~UdpPublisher() {
  if (fd_ >= 0) ::close(fd_);
}

bool UdpPublisher::publish(std::span<const std::byte> datagram) {
  for (;;) {
    const ssize_t n = ::send(fd_, datagram.data(), datagram.size(), kSendFlags);
    if (n >= 0) return static_cast<std::size_t>(n) == datagram.size();
    if (errno != EINTR) return false;  // EAGAIN/ENOBUFS (full), EMSGSIZE, ECONNREFUSED, ...
  }
}

}  // namespace lob::net
