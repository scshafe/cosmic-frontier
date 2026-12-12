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
};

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

  // One step. inputs.size() must equal player_count().
  void step(std::span<const Input> inputs);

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
