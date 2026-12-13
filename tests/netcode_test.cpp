// The server and client matches talking through a simulated pipe (fixed delay,
// jitter, loss; reliable messages are delayed but never lost): joining,
// prediction without corrections on a clean line, convergence on a lossy one,
// other players interpolated close to where the server had them, and bad
// traffic.
#include <cmath>
#include <algorithm>
#include <deque>
#include <functional>
#include <memory>
#include <map>
#include <random>

#include "check.hpp"
#include "cosmic_frontier/client_match.hpp"
#include "cosmic_frontier/server_match.hpp"

using namespace cosmic_frontier;

namespace {

struct Line {
  Micros delay = 25'000;
  Micros jitter = 0;
  double drop = 0;
};

struct Packet {
  Micros at;
  ConnId conn;
  bool reliable;
  std::vector<std::uint8_t> data;
};

Token token_of(std::uint8_t b) {
  Token t;
  t.fill(b);
  return t;
}

class Harness {
 public:
  Harness(const Level& level, std::size_t seats, Line line, std::uint32_t seed = 1)
      : level_(level), line_(line), rng_(seed), server_(level, config(seats)) {}

  static ServerMatchConfig config(std::size_t seats) {
    ServerMatchConfig c;
    c.seats = seats;
    c.token = token_of(7);
    return c;
  }

  std::size_t add_client(Token token = token_of(7)) {
    clients_.push_back(std::make_unique<ClientMatch>(level_));
    const ConnId conn = static_cast<ConnId>(clients_.size());
    send_up(conn, true, clients_.back()->hello(token));
    return clients_.size() - 1;
  }

  void send_up(ConnId conn, bool reliable, std::vector<std::uint8_t> data) {
    push(up_, conn, reliable, std::move(data));
  }

  // Runs for `us` microseconds of simulated time in 1 ms ticks.
  void run(Micros us, const std::function<Input(std::size_t client, const PlayerState&)>& sample) {
    const Micros end = now_ + us;
    while (now_ < end) {
      now_ += 1000;
      deliver(up_, [&](const Packet& p) { server_.on_message(p.conn, p.reliable, p.data); });
      while (static_cast<double>(now_) >= next_server_step_) {
        server_.step();
        next_server_step_ += 1'000'000.0 / kStepsPerSecond;
        for (std::size_t s = 0; s < server_.world().player_count(); ++s)
          history_[server_.world().steps() - 1].push_back(server_.world().player(s));
        while (history_.size() > 600) history_.erase(history_.begin());
      }
      for (auto& o : server_.take_outgoing()) push(down_, o.conn, o.reliable, std::move(o.data));
      for (ConnId c : server_.take_disconnects()) closed_.push_back(c);
      deliver(down_, [&](const Packet& p) {
        if (p.conn >= 1 && p.conn <= clients_.size()) clients_[p.conn - 1]->on_message(p.reliable, p.data);
      });
      for (std::size_t i = 0; i < clients_.size(); ++i) {
        if (gone_.count(i)) continue;
        auto out = clients_[i]->advance(now_, [&](const PlayerState& self) { return sample(i, self); });
        for (auto& m : out) send_up(static_cast<ConnId>(i + 1), false, std::move(m));
      }
    }
  }

  void disconnect(std::size_t client) {
    gone_[client] = true;
    server_.on_disconnect(static_cast<ConnId>(client + 1));
  }

  ServerMatch& server() { return server_; }
  ClientMatch& client(std::size_t i) { return *clients_[i]; }
  // The server's state of a seat after a step, if still recorded.
  const PlayerState* server_state(std::uint64_t step, std::size_t seat) const {
    auto it = history_.find(step);
    return it == history_.end() ? nullptr : &it->second[seat];
  }
  std::uint64_t server_steps() const { return server_.world().steps(); }
  const std::vector<ConnId>& closed() const { return closed_; }
  void set_line(Line l) { line_ = l; }

 private:
  void push(std::deque<Packet>& q, ConnId conn, bool reliable, std::vector<std::uint8_t> data) {
    if (!reliable && std::uniform_real_distribution<double>(0, 1)(rng_) < line_.drop) return;
    Micros at = now_ + line_.delay;
    if (line_.jitter && !reliable) at += static_cast<Micros>(rng_() % static_cast<std::uint64_t>(line_.jitter));
    if (reliable) {  // in order after anything reliable already queued on this connection
      for (const auto& p : q)
        if (p.reliable && p.conn == conn) at = std::max(at, p.at);
    }
    q.push_back({at, conn, reliable, std::move(data)});
  }
  template <class F>
  void deliver(std::deque<Packet>& q, F&& f) {
    std::deque<Packet> later;
    std::vector<Packet> now;
    for (auto& p : q) {
      if (p.at <= now_) now.push_back(std::move(p));
      else later.push_back(std::move(p));
    }
    q = std::move(later);
    std::stable_sort(now.begin(), now.end(), [](const Packet& a, const Packet& b) { return a.at < b.at; });
    for (auto& p : now) f(p);
  }

  Level level_;
  Line line_;
  std::mt19937_64 rng_;
  ServerMatch server_;
  std::vector<std::unique_ptr<ClientMatch>> clients_;
  std::deque<Packet> up_, down_;
  std::map<std::uint64_t, std::vector<PlayerState>> history_;
  std::map<std::size_t, bool> gone_;
  std::vector<ConnId> closed_;
  Micros now_ = 0;
  double next_server_step_ = 0;
};

Input walker(std::size_t client, std::uint32_t step) {
  // Each client walks its own pattern; started far apart, they never meet.
  Input in;
  in.buttons = static_cast<std::uint8_t>(kForward | ((step / 90) % 2 ? kLeft : 0) | (step % 70 == 0 ? kJump : 0) |
                                         (step % 240 < 50 ? kBoost : 0));
  in.yaw = static_cast<std::uint16_t>(client * 20000 + step * 40);
  return in;
}

}  // namespace

int main() {
  const Level box = must_load(CF_LEVELS_DIR "/box.level");

  {  // Joining and refusals.
    Harness h(box, 1, Line{});
    std::size_t a = h.add_client();
    std::size_t b = h.add_client();                 // the match is full
    std::size_t c = h.add_client(token_of(9));      // wrong token
    h.run(200'000, [](std::size_t, const PlayerState&) { return Input{}; });
    CHECK(h.client(a).state() == ClientMatch::State::Playing && h.client(a).seat() == 0);
    CHECK(h.client(b).state() == ClientMatch::State::Refused && h.client(b).refused() == RefuseReason::Full);
    CHECK(h.client(c).state() == ClientMatch::State::Refused && h.client(c).refused() == RefuseReason::Token);
    Hello old;
    old.version = 99;
    old.token = token_of(7);
    h.send_up(50, true, encode(old));
    h.run(100'000, [](std::size_t, const PlayerState&) { return Input{}; });
    CHECK(h.server().stats().refused == 3);
    // A seat freed by a disconnect is taken by the next player.
    h.disconnect(a);
    CHECK(h.server().players() == 0);
    std::size_t d = h.add_client();
    h.run(200'000, [](std::size_t, const PlayerState&) { return Input{}; });
    CHECK(h.client(d).state() == ClientMatch::State::Playing && h.client(d).seat() == 0);
  }

  {  // A clean line: predictions are exactly right, and others are drawn
     // close to where the server had them interp_delay steps ago.
    Harness h(box, 4, Line{25'000, 0, 0});
    for (int i = 0; i < 3; ++i) h.add_client();
    std::vector<std::uint32_t> step_of(3, 0);
    h.run(10'000'000, [&](std::size_t c, const PlayerState&) { return walker(c, step_of[c]++); });
    std::uint64_t corrections = 0;
    for (std::size_t i = 0; i < 3; ++i) {
      const auto& s = h.client(i).stats();
      corrections += s.corrections;
      CHECK(s.updates > 250);  // 30 a second for 10 s, less the first moments
      CHECK(s.updates_undecodable == 0);
      CHECK(s.clock_jumps <= 1);
    }
    CHECK(corrections == 0);
    CHECK(h.server().stats().inputs_missing < 3 * 20);  // only before the first inputs arrive
    // Each client's prediction for a recent step equals the server's state then.
    const std::uint64_t check_step = h.server_steps() - 10;
    for (std::size_t i = 0; i < 3; ++i) {
      auto p = h.client(i).predicted(static_cast<std::uint32_t>(check_step));
      const PlayerState* s = h.server_state(check_step, h.client(i).seat());
      CHECK(p && s && own_state(*p) == own_state(*s));
    }
    // Client 0 draws client 1 where the server had it at the render step.
    const double rs = h.client(0).render_step();
    auto other = h.client(0).other(h.client(1).seat());
    const PlayerState* truth = h.server_state(static_cast<std::uint64_t>(std::lround(rs)), h.client(1).seat());
    CHECK(other && truth);
    if (other && truth) {
      float d = 0;
      for (int k = 0; k < 3; ++k) d += (other->pos[k] - truth->pos[k]) * (other->pos[k] - truth->pos[k]);
      std::printf("netcode: other drawn %.3f m from the server's, vel y %.2f\n", std::sqrt(d), truth->vel[1]);
      CHECK(std::sqrt(d) < 0.15f);  // within about one step of walking
    }
    // Nobody draws a seat that is empty.
    CHECK(!h.client(0).other(3));
  }

  {  // A bad line (10% loss, 30 ms jitter): corrections happen, the client
     // never drifts far, and once the player stands still they agree exactly.
    Harness h(box, 2, Line{40'000, 30'000, 0.10}, 5);
    h.add_client();
    h.add_client();
    std::vector<std::uint32_t> step_of(2, 0);
    h.run(8'000'000, [&](std::size_t c, const PlayerState&) { return walker(c, step_of[c]++); });
    h.run(2'000'000, [&](std::size_t, const PlayerState& self) { return Input{0, self.yaw, 0}; });
    for (std::size_t i = 0; i < 2; ++i) {
      const auto& s = h.client(i).stats();
      CHECK(s.updates > 200);
      CHECK(s.updates_undecodable < s.updates / 10);
      const PlayerState& own = h.client(i).own();
      const PlayerState& srv = h.server().world().player(h.client(i).seat());
      CHECK(own_state(own) == own_state(srv));
      if (s.corrections)
        CHECK(s.correction_distance_sum / static_cast<double>(s.corrections) < 1.0);
    }
    CHECK(h.server().stats().inputs_missing > 0);  // the loss was real
  }

  {  // Bad traffic: junk from a stranger or a player gets them disconnected.
    Harness h(box, 2, Line{});
    std::size_t a = h.add_client();
    h.run(100'000, [](std::size_t, const PlayerState&) { return Input{}; });
    std::vector<std::uint8_t> junk{4, 0xff, 0xff};
    for (int i = 0; i < 50; ++i) h.send_up(77, false, junk);
    for (int i = 0; i < 50; ++i) h.send_up(static_cast<ConnId>(a + 1), true, junk);  // inputs must be unreliable
    h.run(100'000, [](std::size_t, const PlayerState&) { return Input{}; });
    CHECK(h.closed().size() == 2);
    CHECK(h.server().players() == 0);
  }
  {  // Shooting through the real client: one player aims at the other where
     // its own screen draws it and holds fire; the other stands still. The
     // shooter gets hit markers, the target goes down (and stops moving),
     // comes back three seconds later, and nobody's prediction was wrong.
    const Level open = must_parse(R"(format 1
name Test Duel
box 0 -50 0 6000 100 6000 0 0 0 808080
spawn 0 0 0 0
spawn 0 0 -1200 180
)");
    Harness h(open, 2, Line{30'000, 4'000, 0.0}, 4);
    const std::size_t a = h.add_client(), b = h.add_client();
    h.run(1'000'000, [](std::size_t, const PlayerState& self) { return Input{0, self.yaw, 0, 0}; });
    std::vector<GameEvent> a_events, b_events;
    std::vector<ShotEvent> b_shots;
    bool b_was_down = false;
    int a_down_steps_moved = 0;
    auto shoot = [&](std::size_t c, const PlayerState& self) {
      if (c != a) return Input{0, self.yaw, 0, 0};
      auto target = h.client(a).other(h.client(b).seat());
      if (!target) return Input{0, self.yaw, 0, 0};
      const float dx = target->pos[0] - self.pos[0];
      const float dy = target->pos[1] + 1.0f - (self.pos[1] + kEyeHeight);
      const float dz = target->pos[2] - self.pos[2];
      const float yaw = std::atan2(-dx, -dz), pitch = std::atan2(dy, std::sqrt(dx * dx + dz * dz));
      constexpr float kPi = 3.14159265f;
      Input in;
      in.buttons = kFire;
      in.yaw = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(yaw / (2 * kPi) * kYawUnitsPerTurn)) &
                                          0xffff);
      in.pitch = static_cast<std::int16_t>(std::lround(pitch / (kPi / 2) * kPitchLimit));
      return in;
    };
    PlayerState b_at_down;
    for (int i = 0; i < 60; ++i) {  // six seconds in tenths
      h.run(100'000, shoot);
      for (auto& e : h.client(a).take_events()) a_events.push_back(e);
      for (auto& e : h.client(b).take_events()) b_events.push_back(e);
      for (auto& sh : h.client(b).take_shots()) b_shots.push_back(sh);
      if (h.client(b).down()) {
        if (!b_was_down) b_at_down = h.client(b).own();
        b_was_down = true;
        if (h.client(b).own().pos[0] != b_at_down.pos[0] || h.client(b).own().pos[2] != b_at_down.pos[2])
          ++a_down_steps_moved;
      }
    }
    const auto& st = h.server().stats();
    std::size_t hits_a = 0, kills_a = 0, hits_b = 0, kills_b = 0;
    for (auto& e : a_events) (e.type == EventType::Hit ? hits_a : kills_a)++;
    for (auto& e : b_events) (e.type == EventType::Hit ? hits_b : kills_b)++;
    CHECK(st.kills >= 1);
    CHECK(st.hits >= 5);
    CHECK(hits_a == st.hits && hits_b == st.hits);  // every hit reached both, exactly once
    CHECK(kills_a == st.kills && kills_b == st.kills);
    CHECK(b_shots.size() >= st.shots - 2);  // the target saw the shots (the newest may still be in flight)
    CHECK(b_was_down && a_down_steps_moved == 0);
    CHECK(h.client(b).stats().respawns >= 1);
    CHECK(h.client(a).stats().corrections == 0 && h.client(b).stats().corrections == 0);
    // On this 30 ms line a shot is judged about 11 steps back: within the limit.
    CHECK(st.rewound_steps <= st.shots * kRewindLimitSteps);
    std::fprintf(stderr, "netcode: shooting: %llu shots, %llu hits, %llu take-downs, judged %.1f steps back\n",
                 static_cast<unsigned long long>(st.shots), static_cast<unsigned long long>(st.hits),
                 static_cast<unsigned long long>(st.kills),
                 static_cast<double>(st.rewound_steps) / static_cast<double>(std::max<std::uint64_t>(1, st.shots)));
  }
  return finish("netcode");
}
