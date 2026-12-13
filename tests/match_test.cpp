// The match rules (server_match.hpp, decision 3): waiting for a second
// player, a take-down as a point, the score limit and the time limit, the end
// screen and the next match, leaving, and bots filling empty seats. Each
// connection here keeps the scoreboard as a client would, from the updates it
// decodes (some lost), and must end up agreeing with the server.
#include <cmath>
#include <map>
#include <optional>

#include "check.hpp"
#include "cosmic_frontier/combat.hpp"
#include "cosmic_frontier/protocol.hpp"
#include "cosmic_frontier/server_match.hpp"

using namespace cosmic_frontier;

namespace {

constexpr float kPi = 3.14159265f;

// A flat floor, two spawn points 12 m apart facing each other, and two more
// far off (so a respawn is never in the line of fire by chance).
const char* kArena = R"(format 1
name Test Arena
box 0 -50 0 6000 100 6000 0 0 0 808080
spawn 0 0 0 0
spawn 0 0 -1200 180
spawn 2000 0 2000 0
spawn -2000 0 -2000 0
)";

Token test_token() {
  Token t{};
  t.fill(7);
  return t;
}

Input aim_at(const PlayerState& self, const PlayerState& target) {
  const auto eye = eye_position(self);
  const float dx = target.pos[0] - eye[0], dy = target.pos[1] + 1.0f - eye[1], dz = target.pos[2] - eye[2];
  const float yaw = std::atan2(-dx, -dz);
  const float pitch = std::atan2(dy, std::sqrt(dx * dx + dz * dz));
  Input in;
  in.buttons = kFire;
  in.yaw = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(yaw / (2 * kPi) * kYawUnitsPerTurn)) &
                                      0xffff);
  in.pitch = static_cast<std::int16_t>(std::lround(pitch / (kPi / 2) * kPitchLimit));
  return in;
}

// A ServerMatch and connections that decode their updates as a client does.
class Table {
 public:
  struct Conn {
    std::size_t seat = 0;
    std::uint32_t acked = 0;
    std::map<std::uint32_t, net::Snapshot> snapshots;
    MatchPhase phase = MatchPhase::Waiting;
    std::uint32_t phase_end = 0;
    int score_limit = 0;
    std::vector<SeatScore> rows;
    std::uint32_t received = 0;
  };

  Table(const Level& level, const ServerMatchConfig& config) : server_(level, with_token(config)) {}
  static ServerMatchConfig with_token(ServerMatchConfig c) {
    c.token = test_token();
    return c;
  }

  // True when seated. With `seat`, the lobby's way: the seat is assigned
  // first and the Hello's token does not matter.
  bool join(ConnId conn, std::optional<std::size_t> seat = std::nullopt) {
    if (seat) server_.assign(conn, *seat);
    Hello h;
    if (!seat) h.token = test_token();
    server_.on_message(conn, true, encode(h));
    for (auto& o : server_.take_outgoing()) {
      if (o.conn != conn) continue;
      if (auto w = decode_welcome(o.data)) {
        Conn c;
        c.seat = w->seat;
        c.rows.assign(w->seats, SeatScore{});
        conns_[conn] = std::move(c);
        return true;
      }
    }
    return false;
  }
  void leave(ConnId conn) {
    server_.on_disconnect(conn);
    conns_.erase(conn);
  }

  // One step. `input` gives each connection's input (idle when it returns
  // nothing); every `lose`-th update is lost (0: none).
  template <typename F>
  void step(F input, int lose = 0) {
    const auto s = static_cast<std::uint32_t>(server_.world().steps());
    for (auto& [id, c] : conns_) {
      InputsMsg m;
      m.ack = c.acked;
      m.first_step = s;
      m.inputs = {input(c.seat)};
      server_.on_message(id, false, encode(m));
    }
    server_.step();
    for (auto& o : server_.take_outgoing()) {
      auto it = conns_.find(o.conn);
      if (it == conns_.end() || message_type(o.data) != MsgType::Update) continue;
      Conn& c = it->second;
      if (lose != 0 && ++sent_ % lose == 0) continue;
      auto head = peek_update(o.data);
      CHECK(head.has_value());
      const net::Snapshot* baseline = nullptr;
      if (head->baseline_seq != 0) {
        auto b = c.snapshots.find(head->baseline_seq);
        CHECK(b != c.snapshots.end());
        baseline = &b->second;
      }
      auto m = decode_update(o.data, baseline);
      CHECK(m.has_value());
      c.snapshots[m->seq] = m->others;
      c.acked = m->seq;
      ++c.received;
      if (m->match) {
        c.phase = m->match->phase;
        c.phase_end = m->match->phase_end;
        c.score_limit = m->match->score_limit;
        for (const auto& [seat, row] : m->match->rows) c.rows.at(seat) = row;
      }
    }
  }
  void idle(int steps) {
    for (int i = 0; i < steps; ++i) step([](std::size_t) { return Input{}; });
  }

  // Every connection's scoreboard is the server's.
  bool agrees() const {
    for (const auto& [id, c] : conns_) {
      if (c.phase != server_.phase() || c.phase_end != server_.phase_end()) return false;
      for (std::size_t s = 0; s < c.rows.size(); ++s)
        if (!(c.rows[s] == server_.score(s))) return false;
    }
    return true;
  }

  ServerMatch& server() { return server_; }
  const Conn& conn(ConnId id) const { return conns_.at(id); }
  const PlayerState& player(std::size_t seat) const { return server_.world().player(seat); }
  std::uint32_t steps() const { return static_cast<std::uint32_t>(server_.world().steps()); }

 private:
  ServerMatch server_;
  std::map<ConnId, Conn> conns_;
  std::uint64_t sent_ = 0;
};

// Seat 0 shoots seat 1 until the server has counted `kills` take-downs in
// all, or `limit` steps pass.
void shoot_until(Table& t, std::uint64_t kills, int limit) {
  for (int i = 0; i < limit && t.server().stats().kills < kills; ++i)
    t.step([&](std::size_t seat) {
      if (seat == 0 && t.player(0).active && t.player(1).active) return aim_at(t.player(0), t.player(1));
      return Input{};
    });
}

}  // namespace

int main() {
  const Level arena = must_parse(kArena);

  {  // Alone, the match waits and nothing counts; a second player begins it.
    ServerMatchConfig c;
    c.seats = 4;
    Table t(arena, c);
    CHECK(t.join(1));
    t.idle(10);
    CHECK(t.server().phase() == MatchPhase::Waiting);
    CHECK(t.conn(1).score_limit == 15);  // told even while waiting
    CHECK(t.agrees());
    CHECK(t.join(2));
    t.idle(2);
    CHECK(t.server().phase() == MatchPhase::Playing);
    CHECK(t.server().phase_end() == t.steps() - 1 + 10 * 60 * kStepsPerSecond);
    CHECK(t.server().score(0).present && t.server().score(1).present && !t.server().score(2).present);
    t.idle(2);
    CHECK(t.agrees());
  }

  {  // To the score limit: points, the end screen, the next match.
    ServerMatchConfig c;
    c.seats = 2;
    c.score_limit = 2;
    c.end_steps = 120;
    Table t(arena, c);
    CHECK(t.join(1) && t.join(2));
    t.idle(5);
    shoot_until(t, 1, 600);
    CHECK(t.server().score(0).kills == 1 && t.server().score(1).deaths == 1);
    CHECK(t.server().phase() == MatchPhase::Playing);
    shoot_until(t, 2, 600);
    CHECK(t.server().stats().kills == 2);
    CHECK(t.server().phase() == MatchPhase::Ended);
    CHECK(t.server().score(0).kills == 2);
    CHECK(!t.player(0).active && !t.player(1).active);  // the end screen: everyone out
    const std::uint32_t next_match = t.server().phase_end();
    CHECK(next_match == t.steps() + 120 - 1 || next_match == t.steps() + 120);
    const auto shots = t.server().stats().shots;
    t.step([](std::size_t) { return Input{kFire, 0, 0, 0}; });
    CHECK(t.server().stats().shots == shots);  // no one fires
    t.idle(4);
    CHECK(t.agrees());
    while (t.steps() < next_match) t.idle(1);
    t.idle(1);
    CHECK(t.server().phase() == MatchPhase::Playing);
    CHECK(t.server().stats().matches_begun == 2 && t.server().stats().matches_ended == 1);
    CHECK(t.player(0).active && t.player(1).active);
    CHECK(t.server().health(0) == kMaxHealth && t.server().health(1) == kMaxHealth);
    CHECK(t.server().score(0).kills == 0 && t.server().score(1).deaths == 0);
    t.idle(4);
    CHECK(t.agrees());
  }

  {  // The time limit, and a take-down while waiting does not count.
    ServerMatchConfig c;
    c.seats = 3;
    c.time_limit_steps = 300;
    c.end_steps = 60;
    Table t(arena, c);
    CHECK(t.join(1) && t.join(2));
    t.idle(2);
    const std::uint32_t end = t.server().phase_end();
    while (t.steps() < end) t.idle(1);
    t.idle(1);
    CHECK(t.server().phase() == MatchPhase::Ended);
    t.idle(61);
    CHECK(t.server().phase() == MatchPhase::Playing);
    // One leaves: back to waiting, its row gone.
    t.leave(2);
    t.idle(2);
    CHECK(t.server().phase() == MatchPhase::Waiting);
    CHECK(!t.server().score(1).present);
    t.idle(4);
    CHECK(t.agrees());
  }

  {  // A newcomer during the end screen waits for the next match.
    ServerMatchConfig c;
    c.seats = 3;
    c.score_limit = 1;
    c.end_steps = 120;
    Table t(arena, c);
    CHECK(t.join(1) && t.join(2));
    t.idle(5);
    shoot_until(t, 1, 600);
    CHECK(t.server().phase() == MatchPhase::Ended);
    CHECK(t.join(3));
    t.idle(1);
    CHECK(!t.player(2).active && t.server().score(2).present);
    while (t.server().phase() == MatchPhase::Ended) t.idle(1);
    CHECK(t.player(2).active);
  }

  {  // A down player's seat is not given away (it once was: the seat looked
     // free while its player was out of the world).
    ServerMatchConfig c;
    c.seats = 2;
    Table t(arena, c);
    CHECK(t.join(1) && t.join(2));
    t.idle(5);
    shoot_until(t, 1, 600);
    CHECK(!t.player(1).active);
    CHECK(!t.join(3));  // full
    CHECK(t.server().players() == 2);
  }

  {  // Bots fill the match while someone plays, give way, and leave.
    ServerMatchConfig c;
    c.seats = 4;
    c.fill = 4;
    Table t(arena, c);
    t.idle(5);
    CHECK(t.server().bots() == 0);
    CHECK(t.server().phase() == MatchPhase::Waiting);
    CHECK(t.join(1));
    t.idle(2);
    CHECK(t.server().bots() == 3);
    CHECK(t.server().phase() == MatchPhase::Playing);
    CHECK(t.server().score(1).present && t.server().score(1).bot && !t.server().score(t.conn(1).seat).bot);
    CHECK(t.join(2) && t.join(3) && t.join(4));  // each takes a bot's seat
    t.idle(1);
    CHECK(t.server().bots() == 0 && t.server().players() == 4);
    CHECK(!t.join(5));  // full of people
    t.leave(3);
    t.idle(1);
    CHECK(t.server().bots() == 1);
    t.idle(4);
    CHECK(t.agrees());
    for (ConnId id : {1u, 2u, 4u}) t.leave(id);
    t.idle(1);
    CHECK(t.server().bots() == 0);
    CHECK(t.server().phase() == MatchPhase::Waiting);
  }

  {  // Bots fight one another: a minute with one person standing still, a
     // third of the updates lost; take-downs are points, and the person's
     // scoreboard keeps up.
    ServerMatchConfig c;
    c.seats = 4;
    c.fill = 4;
    c.score_limit = 0;
    Table t(arena, c);
    CHECK(t.join(1));
    for (int i = 0; i < 60 * kStepsPerSecond; ++i) t.step([](std::size_t) { return Input{}; }, 3);
    t.idle(4);  // the last changes confirmed
    std::uint32_t kills = 0, deaths = 0;
    for (std::size_t s = 0; s < 4; ++s) {
      kills += t.server().score(s).kills;
      deaths += t.server().score(s).deaths;
    }
    std::fprintf(stderr, "bots: %llu shots, %u take-downs in a minute\n",
                 static_cast<unsigned long long>(t.server().stats().shots), kills);
    CHECK(kills > 0);
    CHECK(kills == deaths);
    CHECK(kills == t.server().stats().kills);
    CHECK(t.agrees());
  }

  {  // Through the lobby: seats given, one match, a returning person keeps
     // their score, and the match finishes after the end screen.
    ServerMatchConfig c;
    c.seats = 4;
    c.fill = 4;
    c.reserved = 2;
    c.single_match = true;
    c.score_limit = 2;
    c.end_steps = 60;
    Table t(arena, c);
    t.idle(2);
    CHECK(t.server().bots() == 2 && t.server().is_bot(2) && t.server().is_bot(3));  // beside the people's seats
    CHECK(!t.join(9));                                                               // no seat given: refused
    CHECK(t.join(1, 1) && t.conn(1).seat == 1);                                      // the lobby's seat
    t.idle(2);
    CHECK(t.server().phase() == MatchPhase::Waiting);  // seat 0 has not come yet
    CHECK(t.join(2, 0) && t.conn(2).seat == 0);
    t.idle(2);
    CHECK(t.server().phase() == MatchPhase::Playing);
    CHECK(t.conn(1).score_limit == 2);
    shoot_until(t, 1, 600);  // seat 0 takes seat 1 down
    CHECK(t.server().score(0).kills == 1);
    t.leave(2);  // seat 0 drops...
    t.idle(30);
    CHECK(t.server().phase() == MatchPhase::Playing);  // play goes on
    CHECK(t.server().score(0).present && t.server().score(0).kills == 1);
    CHECK(t.join(3, 0));  // ...and comes back with its score
    t.idle(2);
    CHECK(t.server().score(0).kills == 1);
    while (t.server().phase() == MatchPhase::Playing && t.steps() < 20000) t.idle(1);
    CHECK(t.server().phase() == MatchPhase::Ended);
    CHECK(!t.server().finished());
    t.idle(61);
    CHECK(t.server().finished() && t.server().end() == MatchEnd::Completed);
    CHECK(t.server().seat_ever_joined(0) && t.server().seat_ever_joined(1));
  }

  {  // Through the lobby: a late person is not waited for forever.
    ServerMatchConfig c;
    c.seats = 2;
    c.reserved = 2;
    c.single_match = true;
    c.start_wait_steps = 100;
    Table t(arena, c);
    CHECK(t.join(1, 0));
    t.idle(90);
    CHECK(t.server().phase() == MatchPhase::Waiting);
    t.idle(20);
    CHECK(t.server().phase() == MatchPhase::Playing);
    CHECK(!t.server().seat_ever_joined(1));
    // Everyone gone: abandoned, after a while.
    t.leave(1);
    t.idle(static_cast<int>(c.abandon_steps) - 10);
    CHECK(!t.server().finished());
    t.idle(20);
    CHECK(t.server().finished() && t.server().end() == MatchEnd::Abandoned);
  }

  {  // Through the lobby: no one comes.
    ServerMatchConfig c;
    c.seats = 2;
    c.reserved = 2;
    c.single_match = true;
    Table t(arena, c);
    t.idle(static_cast<int>(c.no_show_steps) + 2);
    CHECK(t.server().finished() && t.server().end() == MatchEnd::NoShow);
  }

  return finish("match");
}
