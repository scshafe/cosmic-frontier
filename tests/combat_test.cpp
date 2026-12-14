// Shooting (combat.hpp, the server's rules in server_match.cpp): the shot's
// geometry, the rifle's rate and damage, head hits, walls, taking a player
// down and bringing it back, the rewind (a shot is judged where the shooter
// saw the target, at most 250 ms back), and the events each player is sent.
//
// The server is driven directly here, with messages made by hand, on a test
// arena: a flat floor and two spawn points 12 m apart facing each other.
#include <cmath>
#include <map>

#include "check.hpp"
#include "cosmic_frontier/combat.hpp"
#include "cosmic_frontier/protocol.hpp"
#include "cosmic_frontier/server_match.hpp"

using namespace cosmic_frontier;

namespace {

constexpr float kPi = 3.14159265f;

const char* kArena = R"(format 1
name Test Arena
box 0 -50 0 6000 100 6000 0 0 0 808080
spawn 0 0 0 0
spawn 0 0 -1200 180
spawn 2000 0 2000 0
)";

// The same with a wall across the line between the first two spawn points.
const char* kWalled = R"(format 1
name Test Arena With A Wall
box 0 -50 0 6000 100 6000 0 0 0 808080
box 0 200 -600 400 400 20 0 0 0 a0a0a0
spawn 0 0 0 0
spawn 0 0 -1200 180
)";

bool near(float a, float b, float eps) { return std::fabs(a - b) <= eps; }

Token test_token() {
  Token t{};
  t.fill(9);
  return t;
}

// Aim from a player's eye at a point.
Input aim_at(const PlayerState& self, const std::array<float, 3>& at, std::uint8_t buttons = kFire) {
  const auto eye = eye_position(self);
  const float dx = at[0] - eye[0], dy = at[1] - eye[1], dz = at[2] - eye[2];
  const float yaw = std::atan2(-dx, -dz);
  const float pitch = std::atan2(dy, std::sqrt(dx * dx + dz * dz));
  Input in;
  in.buttons = buttons;
  in.yaw = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(yaw / (2 * kPi) * kYawUnitsPerTurn)) &
                                      0xffff);
  in.pitch = static_cast<std::int16_t>(std::lround(pitch / (kPi / 2) * kPitchLimit));
  return in;
}

std::array<float, 3> chest_of(const PlayerState& p) { return {p.pos[0], p.pos[1] + 1.0f, p.pos[2]}; }

// Two players on a ServerMatch, connection 1 (seat 0) and 2 (seat 1).
class Duel {
 public:
  explicit Duel(const Level& level) : server_(level, config()) {
    for (ConnId c : {1u, 2u}) {
      Hello h;
      h.token = test_token();
      server_.on_message(c, true, encode(h));
    }
    take();
  }
  static ServerMatchConfig config() {
    ServerMatchConfig c;
    c.seats = 2;
    c.token = test_token();
    return c;
  }

  // One step with these inputs (and the given acks), then what each
  // connection was sent, decoded (updates only, against their baselines as a
  // client would).
  void step(const Input& a, const Input& b, std::uint32_t ack_a = 0, std::uint32_t ack_b = 0) {
    const auto s = static_cast<std::uint32_t>(server_.world().steps());
    send(1, a, s, ack_a);
    send(2, b, s, ack_b);
    server_.step();
    past_[s] = {server_.world().player(0), server_.world().player(1)};
    take();
  }
  void send(ConnId conn, const Input& in, std::uint32_t step, std::uint32_t ack) {
    InputsMsg m;
    m.ack = ack;
    m.first_step = step;
    m.inputs = {in};
    server_.on_message(conn, false, encode(m));
  }
  void take() {
    for (auto& o : server_.take_outgoing()) {
      if (message_type(o.data) != MsgType::Update) continue;
      auto head = peek_update(o.data);
      if (!head) continue;
      const net::Snapshot* baseline = nullptr;
      if (head->baseline_seq != 0) {
        auto it = snapshots_[o.conn].find(head->baseline_seq);
        if (it == snapshots_[o.conn].end()) {
          ++skipped_;
          continue;
        }
        baseline = &it->second;
      }
      if (auto m = decode_update(o.data, baseline)) {
        snapshots_[o.conn][m->seq] = m->others;
        updates_[o.conn].push_back(*m);
      }
    }
  }

  ServerMatch& server() { return server_; }
  const PlayerState& player(std::size_t seat) const { return server_.world().player(seat); }
  const PlayerState& after(std::uint32_t step, std::size_t seat) { return past_.at(step)[seat]; }
  std::uint32_t steps() const { return static_cast<std::uint32_t>(server_.world().steps()); }
  std::vector<UpdateMsg>& updates(ConnId c) { return updates_[c]; }
  int skipped() const { return skipped_; }

 private:
  ServerMatch server_;
  std::map<std::uint32_t, std::array<PlayerState, 2>> past_;
  std::map<ConnId, std::vector<UpdateMsg>> updates_;
  std::map<ConnId, std::map<std::uint32_t, net::Snapshot>> snapshots_;
  int skipped_ = 0;
};

Input idle_facing(const PlayerState& p) { return Input{0, p.yaw, 0, 0}; }

}  // namespace

int main() {
  {  // Directions and the eye.
    auto d = aim_direction(0, 0);
    CHECK(near(d[0], 0, 1e-6f) && near(d[1], 0, 1e-6f) && near(d[2], -1, 1e-6f));
    d = aim_direction(16384, 0);  // a quarter turn left: along -X
    CHECK(near(d[0], -1, 1e-5f) && near(d[2], 0, 1e-5f));
    d = aim_direction(0, kPitchLimit);
    CHECK(near(d[1], 1, 1e-5f));
    PlayerState p;
    p.pos[1] = 2;
    CHECK(near(eye_position(p)[1], 2 + kEyeHeight, 1e-6f));
  }
  {  // The capsule: front, head, above, beside, behind, inside, range.
    const std::array<float, 3> feet{0, 0, -10};
    auto body = ray_capsule({0, 1.0f, 0}, {0, 0, -1}, 100, feet);
    CHECK(body && near(body->distance, 10 - kPlayerRadius, 1e-4f) && !body->head);
    auto head = ray_capsule({0, 1.6f, 0}, {0, 0, -1}, 100, feet);
    // At 1.6 m the ray meets the top sphere (centre 1.4 m), sqrt(0.4^2 - 0.2^2) in front of the axis.
    CHECK(head && head->head && near(head->distance, 10 - std::sqrt(0.12f), 1e-3f));
    auto top = ray_capsule({0, kPlayerHeight - 0.05f, 0}, {0, 0, -1}, 100, feet);  // through the rounded top
    CHECK(top && top->head && top->distance > 10 - kPlayerRadius);
    CHECK(!ray_capsule({0, kPlayerHeight + 0.05f, 0}, {0, 0, -1}, 100, feet));
    CHECK(!ray_capsule({kPlayerRadius + 0.01f, 1.0f, 0}, {0, 0, -1}, 100, feet));
    CHECK(ray_capsule({kPlayerRadius - 0.01f, 1.0f, 0}, {0, 0, -1}, 100, feet));
    CHECK(!ray_capsule({0, 1.0f, 0}, {0, 0, 1}, 100, feet));
    auto inside = ray_capsule({0, 1.0f, -10}, {0, 0, -1}, 100, feet);
    CHECK(inside && inside->distance == 0);
    CHECK(!ray_capsule({0, 1.0f, 0}, {0, 0, -1}, 9.0f, feet));  // the wall (or range) came first
    // Diagonal, from above: hits the top sphere.
    const float s = std::sqrt(0.5f);
    auto down = ray_capsule({0, 11.4f, 0}, {0, -s, -s}, 100, {0, 0, -10});
    CHECK(down.has_value());
  }
  {  // The farthest spawn point: from the nearest other player.
    const Level a = must_parse(kArena);
    std::array<float, 3> at_first{0, 0, 0};
    CHECK(farthest_spawn(a, std::span(&at_first, 1), 0) == 2);  // (20, 20) is farther than (0, -12)
    std::array<std::array<float, 3>, 2> two{{{0, 0, 0}, {20, 0, 20}}};
    CHECK(farthest_spawn(a, two, 0) == 1);
    CHECK(farthest_spawn(a, {}, 7) == 1);  // nobody else: the fallback, modulo the spawn points
  }
  {  // The level's ray: the box room's east wall's inner face is at x = 20 m.
    const Level box = must_load(CF_LEVELS_DIR "/box.level");
    World w(box, 1);
    const float o[3] = {0, 1, 0}, east[3] = {1, 0, 0}, up[3] = {0, 1, 0};
    CHECK(near(w.level_ray(o, east, 100), 20.0f, 0.05f));
    CHECK(w.level_ray(o, east, 5) == 5);    // nothing within range
    CHECK(w.level_ray(o, up, 100) == 100);  // no ceiling
    PlayerState p;
    p.pos[2] = 10;
    w.set_player(0, p);  // players are not part of the level's ray
    const float north[3] = {0, 0, 1};
    CHECK(near(w.level_ray(o, north, 100), 20.0f, 0.05f));
  }

  const Level arena = must_parse(kArena);
  {  // Joining: the first player at spawn 0, the second at the spawn farthest from it.
    Duel d(arena);
    CHECK(near(d.player(0).pos[2], 0, 0.01f));
    CHECK(near(d.player(1).pos[0], 20, 0.01f) && near(d.player(1).pos[2], 20, 0.01f));
    CHECK(d.server().health(0) == kMaxHealth && d.server().health(1) == kMaxHealth);
  }

  // From here, a level with only the two facing spawn points.
  const Level duel_level = must_parse(R"(format 1
name Test Duel
box 0 -50 0 6000 100 6000 0 0 0 808080
spawn 0 0 0 0
spawn 0 0 -1200 180
)");
  {  // The rate: six shots a second while fire is held; five body hits down a player.
    Duel d(duel_level);
    for (int i = 0; i < 10; ++i) d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));  // settle
    CHECK(near(d.player(1).pos[2], -12, 0.01f));
    const auto& st = d.server().stats();
    int downs_seen = 0;
    for (int i = 0; i < 60; ++i) {
      const Input a = aim_at(d.player(0), chest_of(d.player(1)));
      d.step(a, idle_facing(d.player(1)));
      if (d.server().health(1) == 0) ++downs_seen;
    }
    CHECK(st.shots == 6);
    CHECK(st.hits == 5 && st.head_hits == 0);  // the sixth found no one: the target was down
    CHECK(st.kills == 1);
    CHECK(downs_seen > 0);
    CHECK(!d.player(1).active);
    // Down: no own state, health 0 and a countdown in its updates.
    const auto& u = d.updates(2).back();
    CHECK(!u.has_own && u.health == 0 && u.respawn_in > 0 && u.respawn_in <= kRespawnSteps);
    // Back after 3 seconds, at full health, at the spawn farthest from the shooter.
    int steps_down = 0;
    while (!d.player(1).active && steps_down < 400) {
      d.step(idle_facing(d.player(0)), Input{});
      ++steps_down;
    }
    CHECK(d.player(1).active && d.server().health(1) == kMaxHealth);
    CHECK(steps_down > static_cast<int>(kRespawnSteps) - 60 && steps_down <= static_cast<int>(kRespawnSteps));
    CHECK(near(d.player(1).pos[2], -12, 0.01f));  // the other spawn point is where the shooter stands
    d.step(idle_facing(d.player(0)), Input{});
    d.step(idle_facing(d.player(0)), Input{});  // an update is sent every second step
    CHECK(d.updates(2).back().has_own && d.updates(2).back().health == kMaxHealth);
  }
  {  // Head hits: 40 each, three to take a player down.
    Duel d(duel_level);
    for (int i = 0; i < 10; ++i) d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));
    for (int i = 0; i < 25; ++i) {
      const auto& t = d.player(1);
      d.step(aim_at(d.player(0), {t.pos[0], t.pos[1] + 1.62f, t.pos[2]}), idle_facing(t));
    }
    CHECK(d.server().stats().head_hits == 3 && d.server().stats().kills == 1);
  }
  {  // A wall stops the shot; the shot's end is at the wall.
    const Level walled = must_parse(kWalled);
    Duel d(walled);
    for (int i = 0; i < 10; ++i) d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));
    for (int i = 0; i < 30; ++i) d.step(aim_at(d.player(0), chest_of(d.player(1))), idle_facing(d.player(1)));
    CHECK(d.server().stats().shots == 3 && d.server().stats().hits == 0);
    bool seen = false;
    for (const auto& u : d.updates(2))
      for (const auto& s : u.shots) {
        seen = true;
        CHECK(s.shooter == 0 && near(s.end[2], -5.9f, 0.05f));  // the wall's near face is at z = -5.9
      }
    CHECK(seen);
    for (const auto& u : d.updates(1)) CHECK(u.shots.empty());  // a shooter is not sent its own shots
  }
  {  // The rewind: the target runs sideways; the shooter aims where it was
     // K steps ago. Judged K steps back it hits; judged now it misses; more
     // than 250 ms (15 steps) back is judged at 250 ms, and misses.
    struct Case {
      std::uint32_t aim_back;
      std::uint8_t view_delay;
      bool hit;
    };
    for (const Case c : {Case{8, 64, true}, Case{8, 0, false}, Case{6, 48, true}, Case{24, 192, false},
                         Case{12, 96, true}, Case{15, 120, true}}) {
      Duel d(duel_level);
      for (int i = 0; i < 10; ++i) d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));
      const Input run{kRight, d.player(1).yaw, 0, 0};
      for (int i = 0; i < 40; ++i) d.step(idle_facing(d.player(0)), run);  // up to speed: 0.1 m a step
      const std::uint32_t now = d.steps();
      Input a = aim_at(d.player(0), chest_of(d.after(now - c.aim_back, 1)));
      a.view_delay = c.view_delay;
      d.step(a, run);
      const bool hit = d.server().stats().hits == 1;
      if (hit != c.hit)
        std::fprintf(stderr, "rewind: aimed %u steps back, view_delay %u: %s\n", c.aim_back, c.view_delay,
                     hit ? "hit" : "missed");
      CHECK(hit == c.hit);
    }
  }
  {  // Both fire at once and both go down: every shot of a step is judged
     // before damage is applied.
    Duel d(duel_level);
    for (int i = 0; i < 10; ++i) d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));
    for (int i = 0; i < 50; ++i)
      d.step(aim_at(d.player(0), chest_of(d.player(1))), aim_at(d.player(1), chest_of(d.player(0))));
    CHECK(d.server().stats().kills == 2);
    CHECK(!d.player(0).active && !d.player(1).active);
  }
  {  // Events: the shooter and the victim get each hit, both get the kill,
     // each event repeats in every update until one carrying it is
     // acknowledged, and ids follow on.
    Duel d(duel_level);
    for (int i = 0; i < 10; ++i) d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));
    d.step(aim_at(d.player(0), chest_of(d.player(1))), idle_facing(d.player(1)));
    d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));
    auto& u1 = d.updates(1).back();
    auto& u2 = d.updates(2).back();
    CHECK(u1.events.size() == 1 && u1.events[0].type == EventType::Hit && u1.events[0].shooter == 0 &&
          u1.events[0].victim == 1 && u1.events[0].damage == kRifleDamage && u1.first_event_id == 0);
    CHECK(u2.events == u1.events && u2.health == kMaxHealth - kRifleDamage);
    const std::uint32_t carried = u1.seq;
    d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));
    d.step(idle_facing(d.player(0)), idle_facing(d.player(1)));
    CHECK(d.updates(1).back().events.size() == 1);  // not acknowledged yet: sent again
    // Acknowledge the update that carried it; from then on it is gone.
    d.step(idle_facing(d.player(0)), idle_facing(d.player(1)), carried, 0);
    d.step(idle_facing(d.player(0)), idle_facing(d.player(1)), carried, 0);
    CHECK(d.updates(1).back().events.empty());
    CHECK(d.updates(2).back().events.size() == 1);  // the victim has not acknowledged anything
    CHECK(d.skipped() == 0);
  }
  for (bool wall : {false, true}) {
    auto level = wall ? must_parse(kWalled) : duel_level;
    level.plasma = {{0, 0, 0}};
    Duel d(level);
    d.step({}, {});
    d.step({}, {});
    CHECK(d.updates(1).back().equipment & slot_bit(Slot::Plasma));
    CHECK(!(d.updates(2).back().equipment & slot_bit(Slot::Plasma)));
    CHECK(!d.updates(2).back().pickup);
    Input shot = aim_at(d.player(0), chest_of(d.player(1)));
    shot.selected = Slot::Plasma;
    shot.view_delay = 255;
    Input request;
    request.selected = Slot::Plasma;
    for (int i = 0; i < 10; ++i) d.step(shot, request);
    CHECK(d.server().health(1) == kMaxHealth);
    CHECK(d.updates(2).back().bolts.size() == 1);
    CHECK(player_from_entity(d.updates(1).back().others.front()).selected == Slot::Rifle);
    CHECK(player_from_entity(d.updates(2).back().others.front()).selected == Slot::Plasma);
    for (int i = 0; i < 24; ++i) d.step(Input{kFire}, {});
    CHECK(d.server().stats().shots == 1);  // switching cannot skip the cooldown
    CHECK(d.updates(1).back().bolts.empty());
    CHECK(d.server().health(1) == kMaxHealth - (wall ? 0 : kPlasmaDamage));
    for (int i = 0; i < 36; ++i) d.step(shot, {});
    CHECK(d.server().stats().plasma_shots == 2);
    CHECK(d.server().score(0).kills == (wall ? 0 : 1));
    while (d.steps() < kPickupReturn) d.step({}, {});
    CHECK(!d.updates(1).back().pickup);
    d.step({}, {});
    d.step({}, {});
    CHECK(d.updates(1).back().pickup);
  }
  {
    auto level = duel_level;
    level.plasma = {{0, 0, 0}};
    Duel d(level);
    d.step({}, {});
    Input shot = aim_at(d.player(0), chest_of(d.player(1)));
    shot.selected = Slot::Plasma;
    d.step(shot, {});
    CHECK(!d.updates(2).back().bolts.empty());
    d.server().on_disconnect(1);
    Hello join;
    join.token = test_token();
    d.server().on_message(1, true, encode(join));
    for (int i = 0; i < 40; ++i) d.step({}, {});
    CHECK(d.server().health(1) == kMaxHealth);
    CHECK(!(d.updates(1).back().equipment & slot_bit(Slot::Plasma)));
  }
  {
    auto level = duel_level;
    level.plasma = {{0, 0, 0}};
    Duel d(level);
    for (int i = 0; i < 50; ++i) d.step({}, aim_at(d.player(1), chest_of(d.player(0))));
    CHECK(!d.player(0).active);
    for (unsigned i = 0; i < kRespawnSteps; ++i) d.step({}, {});
    CHECK(d.player(0).active && !(d.updates(1).back().equipment & slot_bit(Slot::Plasma)));
  }
  return finish("combat");
}
