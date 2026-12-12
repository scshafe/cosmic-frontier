// cf_bot: headless players for a cf_server (docs/design.md, "Bots from the
// start"). Each bot is the real client (prediction, the step clock,
// interpolation) on its own UDP socket, driven by the wander brain.
//
//   CF_MATCH_TOKEN=<token> cf_bot --server HOST:PORT [--bots N]
//                                         [--seconds N] [--level PATH]
//
// HOST may be a name or an address. Exits 0 when every bot joined and
// received updates, 1 otherwise.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <npk/transport/udp_socket.hpp>

#include "cosmic_frontier/bot.hpp"
#include "cosmic_frontier/host.hpp"

using namespace cosmic_frontier;
namespace nt = npk::transport;

namespace {

int usage() {
  std::fprintf(stderr,
               "usage: CF_MATCH_TOKEN=<token> cf_bot --server HOST:PORT [--bots N] [--seconds N] "
               "[--level PATH]\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  std::string server_arg, level_path = "levels/box.level";
  std::size_t count = 1;
  double seconds = 10;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    const char* v = i + 1 < argc ? argv[i + 1] : nullptr;
    if (!v) return usage();
    ++i;
    if (a == "--server") server_arg = v;
    else if (a == "--bots") count = static_cast<std::size_t>(std::atoi(v));
    else if (a == "--seconds") seconds = std::atof(v);
    else if (a == "--level") level_path = v;
    else return usage();
  }
  if (server_arg.empty() || count == 0 || count > kMaxPlayers || seconds <= 0) return usage();
  const char* token_hex = std::getenv("CF_MATCH_TOKEN");
  auto token = token_hex ? parse_token(token_hex) : std::nullopt;
  if (!token) {
    std::fprintf(stderr, "cf_bot: CF_MATCH_TOKEN must be set to 32 hex digits or 43 characters of base64url\n");
    return 2;
  }
  auto server = resolve_host_port(server_arg);
  if (!server) {
    std::fprintf(stderr, "cf_bot: cannot resolve %s\n", server_arg.c_str());
    return 2;
  }
  auto loaded = load_level(level_path);
  if (auto* e = std::get_if<LevelError>(&loaded)) {
    std::fprintf(stderr, "cf_bot: %s, line %zu: %s\n", level_path.c_str(), e->line, e->message.c_str());
    return 2;
  }
  const Level level = std::get<Level>(loaded);

  std::vector<std::unique_ptr<nt::UdpSocket>> sockets;
  std::vector<std::unique_ptr<ClientHost>> clients;
  std::vector<WanderBot> brains;
  for (std::size_t i = 0; i < count; ++i) {
    std::string error;
    auto local = server->is_v4() ? nt::Address::any_v4(0) : nt::Address::any_v6(0);
    auto s = nt::UdpSocket::bind(local, &error);
    if (!s) {
      std::fprintf(stderr, "cf_bot: cannot open a UDP socket: %s\n", error.c_str());
      return 1;
    }
    sockets.push_back(std::move(s));
    clients.push_back(std::make_unique<ClientHost>(*sockets.back(), *server, level, *token));
    brains.emplace_back(static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) + i,
                        level);
  }
  const nt::Micros began = nt::steady_now_us();
  while (nt::steady_now_us() - began < static_cast<nt::Micros>(seconds * 1e6)) {
    const nt::Micros now = nt::steady_now_us();
    for (std::size_t i = 0; i < count; ++i)
      clients[i]->update(now, [&](const PlayerState& self) { return brains[i].think(self, clients[i]->match()); });
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  int failed = 0;
  for (std::size_t i = 0; i < count; ++i) {
    auto& m = clients[i]->match();
    const auto& s = m.stats();
    const auto rtt = clients[i]->transport().rtt();
    std::printf("bot %zu: %s, seat %zu, %llu updates, %llu corrections, %llu clock jumps, rtt %.1f ms\n", i,
                m.state() == ClientMatch::State::Playing   ? "playing"
                : m.state() == ClientMatch::State::Refused ? "refused"
                : m.state() == ClientMatch::State::Failed  ? "failed"
                                                           : "not joined",
                m.seat(), static_cast<unsigned long long>(s.updates), static_cast<unsigned long long>(s.corrections),
                static_cast<unsigned long long>(s.clock_jumps), rtt ? static_cast<double>(rtt->srtt()) / 1000 : -1.0);
    if (m.state() != ClientMatch::State::Playing || s.updates == 0) ++failed;
  }
  return failed ? 1 : 0;
}
