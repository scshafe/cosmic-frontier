#pragma once

// A bot's brain, milestone 1: wander between the level's spawn points (docs/
// design.md, "Bots from the start"). It sees only its own player, like a
// client does, and chooses an Input each step. Deterministic: the same seed,
// level and states give the same inputs on every platform.

#include <cstdint>

#include "cosmic_frontier/input.hpp"
#include "cosmic_frontier/level.hpp"
#include "cosmic_frontier/world.hpp"

namespace cosmic_frontier {

class WanderBot {
 public:
  WanderBot(std::uint64_t seed, const Level& level);

  Input think(const PlayerState& self);

  std::size_t target() const { return target_; }
  std::uint32_t targets_reached() const { return reached_; }

 private:
  std::uint64_t next_random();
  void pick_target(const PlayerState& self);

  const Level* level_;
  std::uint64_t rng_;
  std::size_t target_ = 0;
  std::uint32_t reached_ = 0;
  std::uint32_t steps_on_target_ = 0;
  std::uint32_t steps_since_progress_ = 0;
  float best_distance_ = 0;
  std::uint16_t yaw_ = 0;
  bool started_ = false;
};

}  // namespace cosmic_frontier
