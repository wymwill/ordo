#include "net/tcp_gateway.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <span>
#include <system_error>
#include <unordered_map>
#include <vector>

#include "net/poller.hpp"
#include "protocol/codec.hpp"

namespace lob::net {
namespace {

// Bytes read per recv() call, and the most read from one connection per poll() (fairness).
constexpr std::size_t kReadChunk = 64 * 1024;
constexpr std::size_t kMaxReadPerPoll = 1024 * 1024;

[[noreturn]] void throw_errno(const char* what) {
  throw std::system_error(errno, std::generic_category(), what);
}

void set_nonblocking(int fd) {
  const int flags = ::fcntl(fd, F_GETFL, 0);
  if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) throw_errno("fcntl");
}

struct Connection {
  std::vector<std::byte> buffer;  ///< Received bytes not yet decoded (a partial message).
  SeqNum next_seq = 1;
};

}  // namespace

struct TcpGateway::Impl {
  CommandSink& sink;
  Poller poller;
  int listen_fd = -1;
  std::uint16_t port = 0;
  std::unordered_map<int, Connection> connections;
  std::vector<std::byte> scratch = std::vector<std::byte>(kReadChunk);  ///< recv() target

  explicit Impl(CommandSink& s) : sink(s) {}

  ~Impl() {
    for (const auto& [fd, conn] : connections) ::close(fd);
    if (listen_fd >= 0) ::close(listen_fd);
  }

  void listen_on(std::uint16_t requested) {
    listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) throw_errno("socket");
    const int one = 1;
    ::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(requested);
    if (::bind(listen_fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0) {
      throw_errno("bind");
    }
    if (::listen(listen_fd, SOMAXCONN) < 0) throw_errno("listen");
    socklen_t len = sizeof(addr);
    if (::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&addr), &len) < 0) {
      throw_errno("getsockname");
    }
    port = ntohs(addr.sin_port);
    set_nonblocking(listen_fd);
    poller.add(listen_fd);
  }

  void accept_all() {
    for (;;) {
      const int fd = ::accept(listen_fd, nullptr, nullptr);
      if (fd < 0) return;  // EAGAIN: no more pending; other errors: try again next poll
      try {
        set_nonblocking(fd);
        const int one = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        poller.add(fd);
        connections.emplace(fd, Connection{});
      } catch (const std::system_error&) {
        ::close(fd);
      }
    }
  }

  void close_connection(int fd) {
    poller.remove(fd);
    ::close(fd);
    connections.erase(fd);
  }

  /// Delivers every complete message at the front of `bytes`. Sets `rest` to the undecoded
  /// tail (a partial message). Returns false if the connection must be closed.
  bool deliver(Connection& conn, std::span<const std::byte> bytes, std::span<const std::byte>& rest,
               std::size_t& delivered) {
    rest = bytes;
    for (;;) {
      const protocol::DecodeResult r = protocol::decode(rest);
      if (r.status == protocol::DecodeStatus::NeedMore) return true;
      if (r.status == protocol::DecodeStatus::Malformed || r.seq != conn.next_seq) return false;
      ++conn.next_seq;
      sink.on_command(r.command);
      ++delivered;
      rest = rest.subspan(r.consumed);
    }
  }

  /// Handles one recv() worth of bytes. Decodes straight from `scratch` when nothing is
  /// buffered; otherwise appends to the connection's partial message first.
  bool on_bytes(Connection& conn, std::span<const std::byte> bytes, std::size_t& delivered) {
    std::span<const std::byte> rest;
    if (conn.buffer.empty()) {
      if (!deliver(conn, bytes, rest, delivered)) return false;
      conn.buffer.assign(rest.begin(), rest.end());
      return true;
    }
    conn.buffer.insert(conn.buffer.end(), bytes.begin(), bytes.end());
    if (!deliver(conn, conn.buffer, rest, delivered)) return false;
    const std::size_t used = conn.buffer.size() - rest.size();
    conn.buffer.erase(conn.buffer.begin(), conn.buffer.begin() + static_cast<std::ptrdiff_t>(used));
    return true;
  }

  /// Reads until EAGAIN (or the fairness cap) and delivers complete messages.
  void read_from(int fd, std::size_t& delivered) {
    const auto it = connections.find(fd);
    if (it == connections.end()) return;
    Connection& conn = it->second;
    std::size_t total = 0;
    while (total < kMaxReadPerPoll) {
      const ssize_t n = ::recv(fd, scratch.data(), scratch.size(), 0);
      if (n > 0) {
        total += static_cast<std::size_t>(n);
        if (!on_bytes(conn, {scratch.data(), static_cast<std::size_t>(n)}, delivered)) {
          close_connection(fd);
          return;
        }
        continue;
      }
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
      if (n < 0 && errno == EINTR) continue;
      close_connection(fd);  // EOF or a socket error; a partial message is discarded
      return;
    }
  }
};

TcpGateway::TcpGateway(std::uint16_t port, CommandSink& sink)
    : impl_(std::make_unique<Impl>(sink)) {
  impl_->listen_on(port);
}

TcpGateway::~TcpGateway() = default;

std::size_t TcpGateway::poll() {
  std::size_t delivered = 0;
  for (const int fd : impl_->poller.wait(0)) {
    if (fd == impl_->listen_fd) {
      impl_->accept_all();
    } else {
      impl_->read_from(fd, delivered);
    }
  }
  return delivered;
}

std::uint16_t TcpGateway::port() const noexcept { return impl_->port; }

std::size_t TcpGateway::connection_count() const noexcept { return impl_->connections.size(); }

}  // namespace lob::net
