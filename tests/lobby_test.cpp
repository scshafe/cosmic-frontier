// Through netplay-kit's lobby (milestone 5): its lobby and game server, with
// our match behind the game server (hosted.hpp), in one process. The lobby
// and the game server's control API speak HTTP on loopback; the game itself
// runs on netplay-kit's simulated network. Two people open a room with two
// bots, take seats, say ready, ask the lobby where to play, join with their
// seats' tokens and play to a score limit of one; the game server reports the
// result, which the lobby then shows. Also: room options this game refuses,
// and a token that is not the seat's.
#include <optional>
#include <string>

#include <npk/gameserver/game_server.hpp>
#include <npk/http/client.hpp>
#include <npk/http/server.hpp>
#include <npk/json/json.hpp>
#include <npk/lobby/lobby.hpp>
#include <npk/transport/sim_link.hpp>

#include "check.hpp"
#include "cosmic_frontier/client/game_client.hpp"
#include "cosmic_frontier/host.hpp"
#include "cosmic_frontier/hosted.hpp"

using namespace cosmic_frontier;
namespace nt = npk::transport;
namespace json = npk::json;

namespace {

const std::string kSecret = "control-secret-for-the-test-0123";
const nt::Address kUdp = nt::Address::v4(10, 0, 0, 1, 7777);

const char* kArena = R"(format 1
name Test Arena
box 0 -50 0 6000 100 6000 0 0 0 808080
spawn 0 0 0 0
spawn 0 0 -1200 180
spawn 2000 0 2000 0
spawn -2000 0 -2000 0
)";

// A loopback TCP port nobody listens on (bound and let go).
std::uint16_t free_port() {
  auto s = npk::http::Server::listen(nt::Address::loopback_v4(0),
                                     [](const npk::http::Request&, const nt::Address&, npk::http::Responder) {});
  CHECK(s != nullptr);
  return s ? s->local_address().port : 0;
}

struct Rig {
  explicit Rig(const Level& level) : net(7) {
    npk::lobby::LobbyConfig lc;
    lc.bind = nt::Address::loopback_v4(0);
    lc.control_secret = kSecret;
    lc.max_seats = 64;
    std::string err;
    lobby = npk::lobby::Lobby::create(lc, &err);
    CHECK(lobby != nullptr);
    net.set_default_conditions({.delay = 10'000, .jitter = 2'000});

    glink = net.make_link(kUdp);
    npk::gameserver::GameServerConfig gc;
    gc.match_factory = match_factory(level);
    gc.control_secret = kSecret;
    const std::uint16_t control = free_port();
    gc.control_bind = nt::Address::loopback_v4(control);
    gc.max_seats = 64;
    gc.transport.seed = 4;
    gc.lobby = "127.0.0.1:" + std::to_string(lobby->address().port);
    gc.advertise_control = "127.0.0.1:" + std::to_string(control);
    gc.advertise_udp = "cosmic-frontier.example:7777";
    gc.register_interval = 1'000'000;
    gs = npk::gameserver::GameServer::create(*glink, std::move(gc), &err);
    if (!gs) std::fprintf(stderr, "game server: %s\n", err.c_str());
    CHECK(gs != nullptr);
  }

  void step() {
    const nt::Micros now = net.now();
    lobby->update(now);
    if (gs) gs->update(now);
    caller.update(now);
    for (auto& p : players) p.game->update(now, client::InputFrame{});
    net.advance(1000);
  }
  void run(nt::Micros d) {
    for (nt::Micros t = 0; t < d; t += 1000) step();
  }

  struct Answer {
    int status = -1;
    json::Value body;
  };
  Answer call(const std::string& method, const std::string& path, const std::string& body = "",
              const std::string& bearer = "") {
    npk::http::OutgoingRequest q;
    q.method = method;
    q.path = path;
    q.body = body;
    if (!bearer.empty()) q.headers.emplace_back("Authorization", "Bearer " + bearer);
    std::optional<npk::http::Result> got;
    CHECK(caller.request(lobby->address(), "lobby", q, net.now(), [&](const npk::http::Result& r) { got = r; }));
    for (int i = 0; i < 6000 && !got; ++i) step();
    CHECK(got.has_value());
    Answer a;
    if (got && got->ok) {
      a.status = got->status;
      if (auto v = json::parse(got->body)) a.body = std::move(*v);
    }
    return a;
  }
  std::string str(const Answer& a, const char* key) {
    const json::Value* v = a.body.find(key);
    return v && v->as_string() ? *v->as_string() : "";
  }

  std::string make_room(int seats, const std::string& options) {
    auto a = call("POST", "/api/rooms",
                  "{\"name\":\"Test\",\"game\":\"cosmic-frontier\",\"seats\":" + std::to_string(seats) +
                      ",\"options\":" + options + "}");
    CHECK(a.status == 201);
    return str(a, "id");
  }
  std::string join(const std::string& room, const std::string& name) {
    auto a = call("POST", "/api/rooms/" + room + "/join", "{\"name\":\"" + name + "\"}");
    CHECK(a.status == 200);
    return str(a, "secret");
  }
  void ready(const std::string& room, const std::string& secret) {
    CHECK(call("POST", "/api/rooms/" + room + "/ready", "{\"ready\":true}", secret).status == 200);
  }
  std::string state(const std::string& room) { return str(call("GET", "/api/rooms/" + room), "state"); }

  struct Player {
    std::unique_ptr<nt::SimLink> link;
    std::unique_ptr<client::GameClient> game;
    std::size_t lobby_seat = 0;
  };

  nt::SimNetwork net;
  std::unique_ptr<npk::lobby::Lobby> lobby;
  std::unique_ptr<nt::SimLink> glink;
  std::unique_ptr<npk::gameserver::GameServer> gs;
  npk::http::Client caller;
  std::vector<Player> players;
};

}  // namespace

int main() {
  const Level arena = must_parse(kArena);

  {  // The options this game takes.
    auto opts = [](const char* text) { return parse_room_options(*json::parse(text), 2); };
    CHECK(opts("{}") && opts("{}")->bots == 0 && opts("{}")->score_limit == 15 && opts("{}")->time_limit_seconds == 600);
    const auto o = opts("{\"bots\":6,\"score_limit\":5,\"time_limit\":300}");
    CHECK(o && o->bots == 6 && o->score_limit == 5 && o->time_limit_seconds == 300);
    CHECK(opts("\"\""));
    for (const char* bad : {"{\"bots\":-1}", "{\"bots\":63}", "{\"bots\":\"2\"}", "{\"score_limit\":256}",
                            "{\"time_limit\":3601}", "{\"map\":1}", "[]", "\"x\"", "{\"bots\":1.5}"})
      CHECK(!opts(bad));
    CHECK(parse_room_options(*json::parse("{\"bots\":62}"), 2));
    CHECK(!parse_room_options(*json::parse("{}"), 0));
  }

  Rig w(arena);
  for (int i = 0; i < 5000 && w.lobby->server_count() == 0; ++i) w.step();
  CHECK(w.lobby->server_count() == 1);  // the game server registered

  // Two people and two bots, first take-down wins.
  const std::string room = w.make_room(2, "{\"bots\":2,\"score_limit\":1,\"time_limit\":0}");
  const std::string ann = w.join(room, "ann"), bob = w.join(room, "bob");
  w.ready(room, ann);
  w.ready(room, bob);
  for (int i = 0; i < 50 && w.state(room) != "playing"; ++i) w.run(20'000);
  {
    const auto r = w.call("GET", "/api/rooms/" + room);
    if (w.str(r, "state") != "playing") std::fprintf(stderr, "room: %s\n", npk::json::dump(r.body).c_str());
  }
  CHECK(w.state(room) == "playing");
  if (w.state(room) != "playing") return finish("lobby");

  // Where to play: each seat's own token.
  std::vector<Rig::Answer> me;
  for (const std::string& secret : {ann, bob}) me.push_back(w.call("POST", "/api/rooms/" + room + "/me", "", secret));
  CHECK(me[0].status == 200 && me[1].status == 200);
  CHECK(w.str(me[0], "token") != w.str(me[1], "token"));
  const json::Value* server = me[0].body.find("server");
  CHECK(server && server->find("udp") && *server->find("udp")->as_string() == "cosmic-frontier.example:7777");

  {  // A wrong token is not let in.
    Rig::Player p;
    p.link = w.net.make_link(nt::Address::v4(10, 1, 0, 9, 5000));
    LobbySeat seat;
    seat.room_id = room;
    seat.token.fill(0xab);
    p.game = std::make_unique<client::GameClient>(arena, *p.link, kUdp, seat);
    w.players.push_back(std::move(p));
    w.run(1'000'000);
    CHECK(w.players.back().game->match().state() != ClientMatch::State::Playing);
    w.players.pop_back();
  }

  for (std::size_t i = 0; i < 2; ++i) {
    Rig::Player p;
    p.link = w.net.make_link(nt::Address::v4(10, 1, 0, static_cast<std::uint8_t>(i + 2), 5000));
    LobbySeat seat;
    seat.room_id = w.str(me[i], "room_id");
    const auto token = parse_seat_token(w.str(me[i], "token"));
    CHECK(token.has_value());
    if (token) seat.token = *token;
    p.lobby_seat = static_cast<std::size_t>(*me[i].body.find("seat")->as_int());
    p.game = std::make_unique<client::GameClient>(arena, *p.link, kUdp, seat);
    w.players.push_back(std::move(p));
  }
  w.run(2'000'000);
  for (const auto& p : w.players) {
    CHECK(p.game->match().state() == ClientMatch::State::Playing);
    CHECK(p.game->match().seat() == p.lobby_seat);  // the lobby's seat is the game's
    CHECK(p.game->match().seats() == 4);
    CHECK(p.game->match().phase() != MatchPhase::Waiting);  // everyone came: it began
  }

  // The bots take someone down soon; then the end screen; then the room is finished.
  bool ended_seen = false;
  for (int i = 0; i < 400 && w.state(room) != "finished"; ++i) {
    w.run(500'000);
    if (w.players[0].game->match().phase() == MatchPhase::Ended && !ended_seen) {
      ended_seen = true;
      CHECK(w.players[0].game->hud().centre.find("\nBack to the lobby in ") != std::string::npos);
    }
  }
  CHECK(ended_seen);
  const auto done = w.call("GET", "/api/rooms/" + room);
  CHECK(w.str(done, "state") == "finished");
  const json::Value* result = done.body.find("result");
  CHECK(result != nullptr);
  if (result) {
    std::fprintf(stderr, "result: %s\n", json::dump(*result).c_str());
    const json::Value* game = result->find("game");  // the lobby's name for our result_json
    CHECK(result->find("outcome") && *result->find("outcome")->as_string() == "completed");
    CHECK(result->find("joined") && result->find("joined")->as_array()->size() == 2);
    CHECK(game && game->find("scores") && game->find("scores")->as_array()->size() == 4);
    CHECK(game && game->find("winners") && game->find("winners")->as_array()->size() >= 1);
    if (game && game->find("scores")) {
      const json::Value& best = game->find("scores")->as_array()->front();
      CHECK(*best.find("kills")->as_int() == 1);
    }
  }
  CHECK(w.players[0].game->match().single_match());
  // Let go by the game server: back to the lobby, not an error.
  w.run(500'000);
  for (const auto& p : w.players) {
    CHECK(p.game->over() && !p.game->lost());
    CHECK(p.game->status() == "Match over");
  }

  // Options the game refuses: the game server answers the lobby 400, and the
  // room goes back to open with an error. (netplay-kit's lobby then avoids
  // that game server for 10 s, as after any refusal, so this comes last.)
  {
    const std::string bad = w.make_room(1, "{\"bots\":\"many\"}");
    w.ready(bad, w.join(bad, "cy"));
    w.run(500'000);
    const auto r = w.call("GET", "/api/rooms/" + bad);
    CHECK(w.str(r, "state") == "open");
    CHECK(w.str(r, "error") == "no_server");
  }
  return finish("lobby");
}
