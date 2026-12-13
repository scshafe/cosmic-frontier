// Movement on Jolt's CharacterVirtual: standing, walking, walls, jumping,
// steps, the ramp and players blocking each other.
#include <cmath>
#include <cstring>
#include <vector>

#include "check.hpp"
#include "cosmic_frontier/world.hpp"

using namespace cosmic_frontier;

namespace {

// A 20 m floor (top at y = 0) and a wall whose near face is at z = -4.75.
const char* kRoom =
    "format 1\nname Test\n"
    "box 0 -50 0 2000 100 2000 0 0 0 808080\n"
    "box 0 200 -500 2000 400 50 0 0 0 808080\n"
    "box 600 12 600 400 25 400 0 0 0 808080\n"  // a 25 cm step, x 4..8, z 4..8
    "spawn 0 0 0 0\n"
    "spawn 300 0 0 0\n";

Input hold(std::uint8_t buttons, std::uint16_t yaw = 0) { return Input{buttons, yaw, 0}; }

void run(World& w, const std::vector<Input>& inputs, int steps) {
  for (int i = 0; i < steps; ++i) w.step(inputs);
}

float horizontal_speed(const PlayerState& p) { return std::sqrt(p.vel[0] * p.vel[0] + p.vel[2] * p.vel[2]); }

}  // namespace

int main() {
  const Level room = must_parse(kRoom);

  {  // Standing still: settles on the floor and stays.
    World w(room, 1);
    run(w, {hold(0)}, 60);
    const auto& p = w.player(0);
    CHECK(p.on_ground);
    CHECK(std::fabs(p.pos[1]) < 0.05f);
    CHECK(p.pos[0] == 0.0f && p.pos[2] == 0.0f);
  }
  {  // Walking forward at yaw 0 goes along -Z at the walk speed.
    World w(room, 1);
    run(w, {hold(kForward)}, 30);
    const auto& p = w.player(0);
    CHECK(p.pos[2] < -1.5f);
    CHECK(std::fabs(p.pos[0]) < 1e-3f);
    CHECK(std::fabs(horizontal_speed(p) - MoveTuning{}.walk_speed) < 0.05f);
    // and the wall stops it
    run(w, {hold(kForward)}, 120);
    CHECK(p.pos[2] > -4.75f + kPlayerRadius - 0.05f);
    CHECK(p.pos[2] < -4.75f + kPlayerRadius + 0.1f);
    // sliding along the wall: forward and right keeps moving along +X
    const float x0 = p.pos[0];
    run(w, {hold(kForward | kRight)}, 30);
    CHECK(p.pos[0] > x0 + 1.5f);
    CHECK(p.pos[2] > -4.75f + kPlayerRadius - 0.05f);
  }
  {  // Strafing right at yaw 0 goes along +X; a quarter turn left walks along -X.
    World w(room, 1);
    run(w, {hold(kRight)}, 30);
    CHECK(w.player(0).pos[0] > 1.5f);
    World t(room, 1);
    run(t, {hold(kForward, 16384)}, 30);
    CHECK(t.player(0).pos[0] < -1.5f);
    CHECK(std::fabs(t.player(0).pos[2]) < 0.01f);
    CHECK(t.player(0).yaw == 16384);
  }
  {  // A jump rises about v^2 / 2g and lands within a second.
    World w(room, 1);
    run(w, {hold(0)}, 10);
    w.step(std::vector<Input>{hold(kJump)});
    float top = 0;
    bool landed = false;
    for (int i = 0; i < 60; ++i) {
      w.step(std::vector<Input>{hold(0)});
      top = std::max(top, w.player(0).pos[1]);
      if (i > 5 && w.player(0).on_ground) landed = true;
    }
    const MoveTuning t;
    const float expected = t.jump_speed * t.jump_speed / (2 * t.gravity);
    CHECK(std::fabs(top - expected) < 0.15f);
    CHECK(landed);
    CHECK(std::fabs(w.player(0).pos[1]) < 0.05f);
  }
  {  // Walking into a 25 cm step climbs it.
    World w(room, 1);
    // From (0,0) facing the step's corner region: yaw for direction (+x, +z)
    // is atan2(-dx, -dz) = -135 degrees.
    const auto yaw = static_cast<std::uint16_t>(-135 * 65536 / 360);
    run(w, {hold(kForward, yaw)}, 90);  // about 8.5 m: onto the step's middle
    const auto& p = w.player(0);
    CHECK(p.pos[0] > 4.5f && p.pos[2] > 4.5f && p.pos[0] < 7.5f && p.pos[2] < 7.5f);
    CHECK(std::fabs(p.pos[1] - 0.245f) < 0.05f);
    CHECK(p.on_ground);
  }
  {  // The box room's ramp leads up to the raised floor (top at 1.5 m).
    const Level box = must_load(CF_LEVELS_DIR "/box.level");
    World w(box, 1);
    // Start west of the ramp: player 0 spawns at (-15, -15); walk to
    // (2, -12) first, then east up the ramp.
    const auto east = static_cast<std::uint16_t>(-90 * 65536 / 360 & 0xffff);
    const float dx = 2.0f - w.player(0).pos[0], dz = -12.0f - w.player(0).pos[2];
    const float yaw_rad = std::atan2(-dx, -dz);
    const auto to_start = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(yaw_rad * 65536 / (2 * 3.14159265f))) & 0xffff);
    const int steps = static_cast<int>(std::sqrt(dx * dx + dz * dz) / (MoveTuning{}.walk_speed * kStepSeconds));
    run(w, {hold(kForward, to_start)}, steps);
    run(w, {hold(kForward, east)}, 100);
    const auto& p = w.player(0);
    CHECK(p.pos[0] > 8.5f && p.pos[0] < 16.0f);
    CHECK(std::fabs(p.pos[1] - 1.5f) < 0.05f);
  }
  {  // Two players walking into each other do not pass through.
    World w(room, 2);  // at x = 0 and x = 3
    const auto west = static_cast<std::uint16_t>(16384), east = static_cast<std::uint16_t>(49152);
    float closest = 100;
    for (int i = 0; i < 120; ++i) {
      w.step(std::vector<Input>{hold(kForward, east), hold(kForward, west)});
      const float d = w.player(1).pos[0] - w.player(0).pos[0];
      closest = std::min(closest, d);
    }
    CHECK(closest > 2 * kPlayerRadius - 0.05f);
  }
  {  // Many players at few spawns are spread out, not stacked in one place.
    World w(room, 18);
    CHECK(w.player(0).pos[0] != w.player(2).pos[0] || w.player(0).pos[2] != w.player(2).pos[2]);
    run(w, std::vector<Input>(18, hold(0)), 120);
    for (std::size_t i = 0; i < 18; ++i) CHECK(w.player(i).pos[1] > -0.1f);
  }
  {  // A player put into another world's state continues exactly as it would
     // have: what client reconciliation relies on. Checked from many states
     // (walking, in the air, on the ramp, against a wall).
    const Level box = must_load(CF_LEVELS_DIR "/box.level");
    World a(box, 1);
    auto input_at = [](int i) {
      return hold(static_cast<std::uint8_t>(kForward | (i % 50 == 0 ? kJump : 0) | ((i / 70) % 2 ? kLeft : 0) |
                                            (i % 160 < 45 ? kBoost : 0)),
                  static_cast<std::uint16_t>(i * 151));
    };
    int mismatches = 0;
    for (int i = 0; i < 900; ++i) {
      a.step(std::vector<Input>{input_at(i)});
      if (i % 37 != 0) continue;
      World b(box, 1);
      b.set_player(0, a.player(0));
      World a2(box, 1);
      a2.set_player(0, a.player(0));
      for (int j = 1; j <= 30; ++j) {
        a2.step_player(0, input_at(i + j));
        b.step_player(0, input_at(i + j));
      }
      const auto& x = a2.player(0);
      const auto& y = b.player(0);
      if (std::memcmp(x.pos, y.pos, sizeof x.pos) != 0 || std::memcmp(x.vel, y.vel, sizeof x.vel) != 0 ||
          x.on_ground != y.on_ground || x.fuel != y.fuel || x.boosting != y.boosting)
        ++mismatches;
    }
    CHECK(mismatches == 0);

    // and the restored state matches the original's continuation
    World c(box, 1);
    std::vector<PlayerState> trace;
    for (int i = 0; i < 300; ++i) {
      c.step(std::vector<Input>{input_at(i)});
      trace.push_back(c.player(0));
    }
    int diverged = 0;
    for (int start = 0; start < 280; start += 23) {
      World d(box, 1);
      d.set_player(0, trace[static_cast<std::size_t>(start)]);
      for (int j = start + 1; j < 300; ++j) d.step_player(0, input_at(j));
      if (std::memcmp(d.player(0).pos, trace.back().pos, sizeof trace.back().pos) != 0) ++diverged;
    }
    CHECK(diverged == 0);
  }
  {  // The boost: lifts off the ground, climbs no faster than its rise speed,
     // spends a step of fuel per step, stops when empty, refills on the ground.
    const MoveTuning t;
    World w(room, 1);
    run(w, {hold(0)}, 30);
    const auto& p = w.player(0);
    CHECK(p.fuel == kBoostFuelSteps && !p.boosting);
    run(w, {hold(kBoost)}, 1);
    CHECK(p.boosting && p.fuel == kBoostFuelSteps - 1);
    CHECK(p.vel[1] > 0);
    run(w, {hold(kBoost)}, 40);
    CHECK(!p.on_ground);
    CHECK(std::fabs(p.vel[1] - t.boost_rise_speed) < 0.01f);  // at the rise speed after 0.36 s
    run(w, {hold(kBoost)}, kBoostFuelSteps - 41);
    CHECK(p.fuel == 0);
    const float top = p.pos[1];
    CHECK(top > 5.0f && top < 7.5f);  // a full tank from the ground: about 6 m
    run(w, {hold(kBoost)}, 1);
    CHECK(!p.boosting && p.fuel == 0);  // empty: holding it does nothing, and it falls
    CHECK(p.vel[1] < t.boost_rise_speed);
    run(w, {hold(kBoost)}, 30);
    CHECK(p.fuel == 0);  // no refill in the air
    run(w, {hold(0)}, 120);  // lands
    CHECK(p.on_ground);
    CHECK(p.fuel > 0);
    run(w, {hold(0)}, kBoostFuelSteps);
    CHECK(p.fuel == kBoostFuelSteps);
    // A jump's faster start is kept, not added to, and burns no fuel.
    run(w, {hold(kJump | kBoost)}, 1);
    CHECK(std::fabs(p.vel[1] - t.jump_speed) < 0.6f);
    CHECK(p.vel[1] <= t.jump_speed + 1e-3f);
    CHECK(!p.boosting && p.fuel == kBoostFuelSteps);
    run(w, {hold(kBoost)}, 30);  // and once it slows to the rise speed, the boost holds it there
    CHECK(p.boosting && std::fabs(p.vel[1] - t.boost_rise_speed) < 0.01f);
    // A respawn fills the tank.
    run(w, {hold(kBoost)}, 30);
    w.respawn(0);
    CHECK(p.fuel == kBoostFuelSteps && !p.boosting);
  }
  {  // Off the edge of the level and falling: back at the spawn point.
    World w(room, 1);
    PlayerState off = w.player(0);
    off.pos[0] = 30.0f;  // past the 20 m floor
    off.pos[1] = -49.9f;
    off.vel[1] = -20.0f;
    off.fuel = 3;
    w.set_player(0, off);
    run(w, {hold(0)}, 1);
    CHECK(w.player(0).pos[0] == 0.0f && w.player(0).pos[1] > -0.1f);
    CHECK(w.player(0).fuel == kBoostFuelSteps);
  }
  {  // An inactive seat is not simulated and does not block anyone.
    World w(room, 2);  // at x = 0 and x = 3
    w.set_active(1, false);
    CHECK(!w.player(1).active);
    const auto east = static_cast<std::uint16_t>(49152);
    run(w, {hold(kForward, east), hold(kForward)}, 60);
    CHECK(w.player(0).pos[0] > 4.0f);  // walked through where seat 1 stands
    w.set_active(1, true);
    CHECK(w.player(1).active && w.player(1).pos[0] == 3.0f);
  }
  return finish("movement");
}
