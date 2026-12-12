#pragma once

// A tiny HTTP answer for the deploy's health check (deploy/stack/README.md):
// GET /healthz on a loopback TCP port answers 200 with the match's counters,
// anything else 404. It is polled from the game loop, never a thread of its
// own, so it stops answering when the loop stops. Requests are bounded: a
// few connections at once, 1 KB each, 2 seconds to send the request line.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cosmic_frontier {

class HealthServer {
 public:
  // Listens on 127.0.0.1:port (0 picks a free port). Nothing on failure.
  static std::unique_ptr<HealthServer> listen(std::uint16_t port, std::string* error);
  ~HealthServer();

  std::uint16_t port() const { return port_; }

  // Accepts, reads and answers whatever is ready, without blocking. body is
  // the JSON for /healthz.
  void poll(std::int64_t now_us, const std::string& body);

 private:
  struct Conn {
    int fd = -1;
    std::int64_t deadline = 0;
    std::string in;
  };
  HealthServer() = default;
  void answer(Conn& c, const std::string& body);

  int fd_ = -1;
  std::uint16_t port_ = 0;
  std::vector<Conn> conns_;
};

}  // namespace cosmic_frontier
