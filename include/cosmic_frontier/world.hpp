#pragma once

// The simulation of one match, milestone 1: a level and players walking in it
// (docs/design.md, "Milestones"). It steps at a fixed 60 steps a second from
// one Input per player and is deterministic across platforms: the same level
// and inputs give the same hash() on Linux and macOS.
//
// Jolt is an implementation detail: it does not appear in this header, so
// code that only reads the world (renderer, network) does not include it.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "cosmic_frontier/input.hpp"
#include "cosmic_frontier/level.hpp"

namespace cosmic_frontier {

inline constexpr int kStepsPerSecond = 60;
inline constexpr float kStepSeconds = 1.0f / kStepsPerSecond;
inline constexpr std::size_t kMaxPlayers = 64;

// Positions and velocities are rounded to these at the end of every step, so
// the state is exactly what the network can carry (docs/design.md, point 2).
inline constexpr float kPositionQuantum = 1.0f / 512.0f;  // metres
inline constexpr float kVelocityQuantum = 1.0f / 256.0f;  // metres a second

// Movement numbers. SI units.
struct MoveTuning {
  float walk_speed = 6.0f;      // m/s on the ground
  float ground_accel = 60.0f;   // m/s^2 towards the wished velocity on the ground
  float air_accel = 10.0f;      // m/s^2 in the air
  float jump_speed = 7.0f;      // m/s upwards
  float gravity = 20.0f;        // m/s^2
  float max_fall_speed = 40.0f; // m/s
  // The jetpack boost (decision 2): while Boost is held and there is fuel, an
  // upward push beyond gravity, up to a climbing speed.
  float boost_accel = 34.0f;      // m/s^2 upwards (net of gravity: 14)
  float boost_rise_speed = 5.0f;  // m/s: it pushes no faster upwards than this
};

// Boost fuel, in steps of boosting: 1.5 s full. It refills one step per step
// on the ground (1.5 s from empty) and is full at every spawn.
inline constexpr std::uint8_t kBoostFuelSteps = 90;

// A player whose feet fall below this height (m) is put back at their spawn
// point: a level with a gap, or a way over its walls, cannot lose anyone.
inline constexpr float kOutOfWorldY = -50.0f;

// The player body: a standing capsule; position is the feet.
inline constexpr float kPlayerHeight = 1.8f;
inline constexpr float kPlayerRadius = 0.4f;
inline constexpr float kEyeHeight = 1.6f;

struct PlayerState {
  float pos[3] = {};  // feet
  float vel[3] = {};
  std::uint16_t yaw = 0;
  std::int16_t pitch = 0;
  bool on_ground = false;
  bool boosting = false;                  // the boost pushed this step (others see the flame)
  std::uint8_t fuel = kBoostFuelSteps;    // boost left, in steps
  bool active = true;  // an inactive seat is not simulated, not solid, and not sent
  Slot selected = Slot::Rifle;  // remote presentation only; not movement prediction
};

// The unit vector a yaw looks along, horizontally (x, z).
void yaw_forward(std::uint16_t yaw, float& x, float& z);

class World {
 public:
  // Every seat starts at a spawn point: seat s at spawn s mod n, spread out
  // around it when several share one. players: 1..kMaxPlayers.
  World(const Level& level, std::size_t players, const MoveTuning& tuning = {});
  ~World();
  World(const World&) = delete;
  World& operator=(const World&) = delete;

  // One step. inputs.size() must equal player_count(). Active players move in
  // seat order; inactive seats' inputs are ignored.
  void step(std::span<const Input> inputs);

  // Moves one player by one step without advancing steps(): the client's
  // prediction of its own player. step() is step_player for every active
  // seat in order, then ++steps().
  void step_player(std::size_t seat, const Input& input);

  // Puts a player into a state: position, velocity, yaw and pitch, and its
  // contacts are found again at that position (on_ground follows from them).
  // A player's future depends only on this state, its inputs and the world
  // around it, which is what lets the client replay its inputs from a state
  // the server sent. With contacts = false only the position and velocity are
  // set (cheap; for other players that are only obstacles to the client).
  void set_player(std::size_t seat, const PlayerState& state, bool contacts = true);

  // Takes a seat out of the world or puts it back at its spawn point.
  void set_active(std::size_t seat, bool active);
  void respawn(std::size_t seat);
  // Puts a player at one of the level's spawn points (index into
  // level().spawns), standing still and facing the spawn's direction.
  void spawn_at(std::size_t seat, std::size_t spawn);

  // The distance along a ray to the first solid box of the level, or
  // max_distance if it hits none first. dir must be unit length. Players are
  // not hit: combat.hpp tests them separately.
  float level_ray(const float origin[3], const float dir[3], float max_distance) const;

  std::uint64_t steps() const { return steps_; }
  std::size_t player_count() const;
  const PlayerState& player(std::size_t seat) const;
  const Level& level() const;

  // FNV-1a over the step count and every player's state, bit for bit.
  std::uint64_t hash() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::uint64_t steps_ = 0;
};

}  // namespace cosmic_frontier
