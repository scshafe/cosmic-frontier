#include "health.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace cosmic_frontier {
namespace {

constexpr std::size_t kMaxConns = 8;
constexpr std::size_t kMaxRequest = 1024;
constexpr std::int64_t kRequestTimeoutUs = 2'000'000;

bool nonblocking(int fd) {
  const int flags = fcntl(fd, F_GETFL, 0);
  return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

}  // namespace

std::unique_ptr<HealthServer> HealthServer::listen(std::uint16_t port, std::string* error) {
  auto fail = [&](const char* what, int fd) -> std::unique_ptr<HealthServer> {
    if (error) *error = std::string(what) + ": " + std::strerror(errno);
    if (fd >= 0) close(fd);
    return nullptr;
  };
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return fail("socket", fd);
  const int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return fail("bind", fd);
  if (::listen(fd, 8) != 0) return fail("listen", fd);
  if (!nonblocking(fd)) return fail("fcntl", fd);
  socklen_t len = sizeof a;
  if (getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len) != 0) return fail("getsockname", fd);
  std::unique_ptr<HealthServer> s(new HealthServer());
  s->fd_ = fd;
  s->port_ = ntohs(a.sin_port);
  return s;
}

HealthServer::~HealthServer() {
  for (auto& c : conns_) close(c.fd);
  if (fd_ >= 0) close(fd_);
}

void HealthServer::answer(Conn& c, const std::string& body) {
  const bool ok = c.in.rfind("GET /healthz ", 0) == 0 || c.in.rfind("GET /healthz\r", 0) == 0;
  const std::string text = ok ? body : std::string("not found\n");
  std::string out = ok ? "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                       : "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n";
  out += "Content-Length: " + std::to_string(text.size()) + "\r\nConnection: close\r\n\r\n" + text;
  // Small enough for the socket buffer; a client that does not read loses it.
  [[maybe_unused]] const auto sent = send(c.fd, out.data(), out.size(), 0);
}

void HealthServer::poll(std::int64_t now_us, const std::string& body) {
  for (;;) {
    const int fd = accept(fd_, nullptr, nullptr);
    if (fd < 0) break;
    if (conns_.size() >= kMaxConns || !nonblocking(fd)) {
      close(fd);
      continue;
    }
    conns_.push_back({fd, now_us + kRequestTimeoutUs, {}});
  }
  for (std::size_t i = 0; i < conns_.size();) {
    Conn& c = conns_[i];
    bool done = false;
    char buf[512];
    for (;;) {
      const auto n = recv(c.fd, buf, sizeof buf, 0);
      if (n > 0) {
        c.in.append(buf, static_cast<std::size_t>(n));
        if (c.in.size() > kMaxRequest) {
          done = true;
          break;
        }
        continue;
      }
      if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) done = true;
      break;
    }
    if (!done && c.in.find("\r\n") != std::string::npos) {
      answer(c, body);
      done = true;
    }
    if (done || now_us >= c.deadline) {
      close(c.fd);
      conns_[i] = conns_.back();
      conns_.pop_back();
    } else {
      ++i;
    }
  }
}

}  // namespace cosmic_frontier
