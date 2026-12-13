// cf_bot: headless players for a cf_server (docs/design.md, "Bots from the
// start"). Each bot is the real client (prediction, the step clock,
// interpolation) on its own UDP socket, driven by the wander brain.
//
//   CF_MATCH_TOKEN=<token> cf_bot --server HOST:PORT [--bots N]
//                                         [--seconds N] [--level PATH]
//   cf_bot --lobby http://HOST:PORT [--bots N] [--room-bots B] [--score-limit K]
//          [--seconds N] [--level PATH]
//
// HOST may be a name or an address. With --lobby (netplay-kit's lobby, plain
// HTTP: a local stack or the image test), the first bot opens a room with a
// seat for each bot (and B of the server's own bots, first to K), the others
// join it, all say ready, and they play where the lobby says until the match
// is over or N seconds pass. Exits 0 when every bot joined and received
// updates, 1 otherwise.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef CF_WITH_LOBBY
#include <npk/http/client.hpp>
#endif
#include <npk/transport/udp_socket.hpp>

#include "cosmic_frontier/bot.hpp"
#include "cosmic_frontier/host.hpp"
#ifdef CF_WITH_LOBBY
#include "cosmic_frontier/lobby_client.hpp"
#endif

using namespace cosmic_frontier;
namespace nt = npk::transport;

namespace {

int usage() {
  std::fprintf(stderr,
               "usage: CF_MATCH_TOKEN=<token> cf_bot --server HOST:PORT [--bots N] [--seconds N] [--level PATH]\n"
               "       cf_bot --lobby http://HOST:PORT [--bots N] [--room-bots B] [--score-limit K] [--seconds N] "
               "[--level PATH]\n");
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  std::string server_arg, lobby_arg, level_path = "levels/box.level";
  std::size_t count = 1;
#ifdef CF_WITH_LOBBY
  RoomOptions room_options;
#endif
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
#ifdef CF_WITH_LOBBY
    else if (a == "--lobby") lobby_arg = v;
    else if (a == "--room-bots") room_options.bots = static_cast<std::size_t>(std::atoi(v));
    else if (a == "--score-limit") room_options.score_limit = static_cast<std::uint8_t>(std::atoi(v));
#endif
    else return usage();
  }
  if (server_arg.empty() == lobby_arg.empty() || count == 0 || count > kMaxPlayers || seconds <= 0) return usage();
  std::optional<Token> token;
  std::optional<nt::Address> server;
  if (lobby_arg.empty()) {
    const char* token_hex = std::getenv("CF_MATCH_TOKEN");
    token = token_hex ? parse_token(token_hex) : std::nullopt;
    if (!token) {
      std::fprintf(stderr, "cf_bot: CF_MATCH_TOKEN must be set to 32 hex digits or 43 characters of base64url\n");
      return 2;
    }
    server = resolve_host_port(server_arg);
    if (!server) {
      std::fprintf(stderr, "cf_bot: cannot resolve %s\n", server_arg.c_str());
      return 2;
    }
  }
  auto loaded = load_level(level_path);
  if (auto* e = std::get_if<LevelError>(&loaded)) {
    std::fprintf(stderr, "cf_bot: %s, line %zu: %s\n", level_path.c_str(), e->line, e->message.c_str());
    return 2;
  }
  const Level level = std::get<Level>(loaded);

  // Through the lobby: a room, a seat for each bot, ready, and where to play.
  std::vector<LobbySeat> seats;
#ifdef CF_WITH_LOBBY
  const nt::Micros began = nt::steady_now_us();
  if (!lobby_arg.empty()) {
    const auto hp = npk::http::parse_host_port(lobby_arg, 80);
    const auto lobby_addr = hp ? npk::http::resolve(hp->host, hp->port) : std::nullopt;
    if (!lobby_addr) {
      std::fprintf(stderr, "cf_bot: cannot resolve the lobby %s\n", lobby_arg.c_str());
      return 2;
    }
    npk::http::ClientConfig hc;
    hc.timeout = 30'000'000;  // longer than a long-poll
    npk::http::Client http(hc);
    HttpSend send = [&](const HttpCall& c, std::function<void(const HttpReply&)> done) {
      npk::http::OutgoingRequest q;
      q.method = c.method;
      q.path = c.path;
      q.body = c.body;
      if (!c.body.empty()) q.headers.emplace_back("Content-Type", "application/json");
      if (!c.bearer.empty()) q.headers.emplace_back("Authorization", "Bearer " + c.bearer);
      http.request(*lobby_addr, hp->host, q, nt::steady_now_us(), [done](const npk::http::Result& r) {
        done(HttpReply{r.ok, r.status, r.body, r.error});
      });
    };
    std::vector<std::unique_ptr<LobbyClient>> lc;
    for (std::size_t i = 0; i < count; ++i) lc.push_back(std::make_unique<LobbyClient>(send));
    lc[0]->create_room("cf_bot", static_cast<int>(count), room_options, "bot 1");
    bool joined_rest = false, all_ready = false;
    std::string server_text;
    while (nt::steady_now_us() - began < 30'000'000) {
      http.update(nt::steady_now_us());
      for (auto& c : lc) c->update();
      for (auto& c : lc)
        if (c->stage() == LobbyClient::Stage::Failed) {
          std::fprintf(stderr, "cf_bot: lobby: %s\n", c->error().c_str());
          return 1;
        }
      if (!joined_rest && lc[0]->stage() == LobbyClient::Stage::InRoom) {
        joined_rest = true;
        for (std::size_t i = 1; i < count; ++i) lc[i]->join_room(lc[0]->room().id, "bot " + std::to_string(i + 1));
      }
      if (joined_rest && !all_ready &&
          std::all_of(lc.begin(), lc.end(), [](const auto& c) { return c->stage() == LobbyClient::Stage::InRoom; })) {
        all_ready = true;
        for (auto& c : lc) c->set_ready(true);
      }
      if (std::all_of(lc.begin(), lc.end(), [](const auto& c) { return c->stage() == LobbyClient::Stage::Play; })) {
        server_text = lc[0]->play()->udp;
        for (auto& c : lc) seats.push_back(c->play()->seat);
        break;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    if (seats.size() != count) {
      std::fprintf(stderr, "cf_bot: the room did not start (%s)\n",
                   lc[0]->room().error.empty() ? "timed out" : lc[0]->room().error.c_str());
      return 1;
    }
    std::printf("cf_bot: room %s started; playing on %s\n", seats[0].room_id.c_str(), server_text.c_str());
    std::fflush(stdout);
    server = resolve_host_port(server_text);
    if (!server) {
      std::fprintf(stderr, "cf_bot: cannot resolve %s\n", server_text.c_str());
      return 1;
    }
  }

#endif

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
    if (token) clients.push_back(std::make_unique<ClientHost>(*sockets.back(), *server, level, *token));
    else clients.push_back(std::make_unique<ClientHost>(*sockets.back(), *server, level, seats[i]));
    brains.emplace_back(static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) + i,
                        level);
  }
  // A match through the lobby is over when the game server lets go after its end screen.
  auto over = [&](const ClientHost& c) {
    return c.match().single_match() && c.match().phase() == MatchPhase::Ended &&
           c.transport().state() == nt::Client::State::Closed;
  };
  const nt::Micros playing = nt::steady_now_us();
  while (nt::steady_now_us() - playing < static_cast<nt::Micros>(seconds * 1e6)) {
    const nt::Micros now = nt::steady_now_us();
    for (std::size_t i = 0; i < count; ++i)
      clients[i]->update(now, [&](const PlayerState& self) { return brains[i].think(self, clients[i]->match()); });
    if (std::all_of(clients.begin(), clients.end(), [&](const auto& c) { return over(*c); })) {
      std::printf("cf_bot: the match is over\n");
      break;
    }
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
