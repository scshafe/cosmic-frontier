// cf_server: one match of cosmic-frontier on a UDP port (docs/design.md,
// milestone 2). Players connect by address and present the match token.
//
//   CF_MATCH_TOKEN=<token> cf_server [--port 7777] [--level PATH] [--seats 8]
//                                    [--fill N] [--score-limit 15] [--time-limit 600]
//                                    [--ipv6] [--seconds N] [--health-port N]
//
// The match: first to --score-limit take-downs (0: none) or the most when
// --time-limit seconds run out (0: none), then a 15-second end screen and the
// next match. --fill N: while anyone plays, bots fill the match up to N
// players (0, the default: no bots); a person who joins takes a bot's seat.
//
// The token (32 hex digits, or 43 characters of base64url as the deploy host
// generates) comes only from the environment, is never logged, and the server
// refuses to start without one. Every minute it logs one line of counters.
// --port 0 picks a free port; the first line printed says which.
// --health-port N answers GET /healthz on 127.0.0.1:N (0 picks a free port;
// a line says which), for the deploy's health check.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include <npk/transport/udp_socket.hpp>

#include "cosmic_frontier/host.hpp"
#include "cosmic_frontier/version.hpp"
#include "health.hpp"

using namespace cosmic_frontier;
namespace nt = npk::transport;

namespace {

std::atomic<bool> g_stop{false};
void on_signal(int) { g_stop = true; }

int usage() {
  std::fprintf(stderr,
               "usage: CF_MATCH_TOKEN=<token> cf_server [--port N] [--level PATH] [--seats N] [--fill N] "
               "[--score-limit N] [--time-limit SECONDS] [--ipv6] [--seconds N] [--health-port N]\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  int port = 7777;
  std::string level_path = "levels/box.level";
  std::size_t seats = 8;
  bool ipv6 = false;
  double seconds = 0;
  int health_port = -1;
  int fill = 0, score_limit = 15, time_limit = 600;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
    if (a == "--port") {
      const char* v = next();
      if (!v) return usage();
      port = std::atoi(v);
    } else if (a == "--level") {
      const char* v = next();
      if (!v) return usage();
      level_path = v;
    } else if (a == "--seats") {
      const char* v = next();
      if (!v) return usage();
      seats = static_cast<std::size_t>(std::atoi(v));
    } else if (a == "--health-port") {
      const char* v = next();
      if (!v) return usage();
      health_port = std::atoi(v);
      if (health_port < 0 || health_port > 65535) return usage();
    } else if (a == "--fill" || a == "--score-limit" || a == "--time-limit") {
      const char* v = next();
      if (!v) return usage();
      const int n = std::atoi(v);
      if (n < 0) return usage();
      (a == "--fill" ? fill : a == "--score-limit" ? score_limit : time_limit) = n;
    } else if (a == "--ipv6") {
      ipv6 = true;
    } else if (a == "--seconds") {
      const char* v = next();
      if (!v) return usage();
      seconds = std::atof(v);
    } else {
      return usage();
    }
  }
  if (port < 0 || port > 65535 || seats == 0 || seats > kMaxPlayers || static_cast<std::size_t>(fill) > seats ||
      score_limit > 255 || time_limit > 24 * 3600)
    return usage();
  const char* token_text = std::getenv("CF_MATCH_TOKEN");
  auto token = token_text ? parse_token(token_text) : std::nullopt;
  if (!token) {
    std::fprintf(stderr, "cf_server: CF_MATCH_TOKEN must be set to 32 hex digits or 43 characters of base64url\n");
    return 2;
  }
  auto loaded = load_level(level_path);
  if (auto* e = std::get_if<LevelError>(&loaded)) {
    std::fprintf(stderr, "cf_server: %s, line %zu: %s\n", level_path.c_str(), e->line, e->message.c_str());
    return 2;
  }
  const Level level = std::get<Level>(loaded);

  std::string error;
  const auto bind_to = ipv6 ? nt::Address::any_v6(static_cast<std::uint16_t>(port))
                            : nt::Address::any_v4(static_cast<std::uint16_t>(port));
  auto socket = nt::UdpSocket::bind(bind_to, &error);
  if (!socket) {
    std::fprintf(stderr, "cf_server: cannot bind UDP port %d: %s\n", port, error.c_str());
    return 1;
  }
  std::printf("cf_server %s listening on UDP port %u, level \"%s\", %zu seats, bots fill to %d, first to %d or %d s\n",
              version(), socket->local_address().port, level.name.c_str(), seats, fill, score_limit, time_limit);
  std::unique_ptr<HealthServer> health;
  if (health_port >= 0) {
    health = HealthServer::listen(static_cast<std::uint16_t>(health_port), &error);
    if (!health) {
      std::fprintf(stderr, "cf_server: cannot listen on 127.0.0.1:%d for health: %s\n", health_port, error.c_str());
      return 1;
    }
    std::printf("cf_server: health on 127.0.0.1:%u/healthz\n", health->port());
  }
  std::fflush(stdout);

  ServerMatchConfig mc;
  mc.seats = seats;
  mc.token = *token;
  mc.fill = static_cast<std::size_t>(fill);
  mc.score_limit = static_cast<std::uint8_t>(score_limit);
  mc.time_limit_steps = static_cast<std::uint32_t>(time_limit) * kStepsPerSecond;
  nt::ServerConfig sc;
  sc.max_connections = seats + 8;  // room for refusals and reconnects in progress
  ServerHost host(*socket, level, mc, sc);
  host.record_step_times(true);

  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);
  std::signal(SIGPIPE, SIG_IGN);  // a health client that hangs up must not end the server
  const nt::Micros began = nt::steady_now_us();
  nt::Micros next_log = began + 60'000'000;
  ServerMatchStats last{};
  while (!g_stop) {
    const nt::Micros now = nt::steady_now_us();
    if (seconds > 0 && now - began >= static_cast<nt::Micros>(seconds * 1e6)) break;
    host.update(now);
    if (health) {
      static const char* const kPhases[] = {"waiting", "playing", "ended"};
      char body[192];
      std::snprintf(body, sizeof body,
                    "{\"status\":\"ok\",\"players\":%zu,\"bots\":%zu,\"seats\":%zu,\"phase\":\"%s\",\"steps\":%llu}\n",
                    host.match().players(), host.match().bots(), seats,
                    kPhases[static_cast<int>(host.match().phase())],
                    static_cast<unsigned long long>(host.match().world().steps()));
      health->poll(now, body);
    }
    if (now >= next_log) {
      const auto& s = host.match().stats();
      auto& times = host.step_times();
      std::sort(times.begin(), times.end());
      const double median = times.empty() ? 0 : times[times.size() / 2];
      const double p99 = times.empty() ? 0 : times[times.size() * 99 / 100];
      const double players = static_cast<double>(std::max<std::size_t>(1, host.match().players()));
      std::printf(
          "players %zu, bots %zu, matches ended %llu | to each player %.0f B/s, from each %.0f B/s (game payload) | step median %.0f us, p99 %.0f "
          "us | inputs missing %llu, malformed %llu, refused %llu\n",
          host.match().players(), host.match().bots(), static_cast<unsigned long long>(s.matches_ended),
          static_cast<double>(s.update_bytes - last.update_bytes) / 60 / players,
          static_cast<double>(s.input_bytes - last.input_bytes) / 60 / players, median, p99,
          static_cast<unsigned long long>(s.inputs_missing - last.inputs_missing),
          static_cast<unsigned long long>(s.malformed - last.malformed),
          static_cast<unsigned long long>(s.refused - last.refused));
      std::fflush(stdout);
      last = s;
      times.clear();
      next_log += 60'000'000;
    }
    const nt::Micros wake = host.next_step_at();
    const nt::Micros wait = wake - nt::steady_now_us();
    if (wait > 0) std::this_thread::sleep_for(std::chrono::microseconds(wait));
  }
  std::printf("cf_server: stopping after %llu steps\n", static_cast<unsigned long long>(host.match().world().steps()));
  return 0;
}
