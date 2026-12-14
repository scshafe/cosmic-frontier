#pragma once

// A bot's brain (docs/design.md, "Bots from the start"): wander between the
// level's spawn points, and from milestone 4 aim at and shoot the nearest
// player it can see. It sees what a client sees: its own player, the others
// as drawn on its screen, and the level (for lines of sight). It chooses an
// Input each step. Deterministic: the same seed, level and states give the
// same inputs on every platform. With no one in sight it moves exactly as
// the milestone 1 bot did.
//
// Its aim is deliberately human: it notices a target after a reaction time,
// turns at a limited speed, and its aim wanders by a degree or two, so it
// misses some shots.

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "cosmic_frontier/client_match.hpp"
#include "cosmic_frontier/input.hpp"
#include "cosmic_frontier/level.hpp"
#include "cosmic_frontier/world.hpp"

namespace cosmic_frontier {

struct SeenPlayer {
  std::size_t seat = 0;
  PlayerState state;  // as drawn on the bot's screen
};

// The other players as a client draws them now: what a bot playing through
// that client may see.
std::vector<SeenPlayer> seen_players(const ClientMatch& match);

class WanderBot {
 public:
  WanderBot(std::uint64_t seed, const Level& level);

  Input think(const PlayerState& self);
  // world: the bot's client world, for lines of sight to the others.
  Input think(const PlayerState& self, std::span<const SeenPlayer> others, const World* world);
  // As a player of that client: its screen and its world.
  Input think(const PlayerState& self, const ClientMatch& match) {
    const auto seen = seen_players(match);
    Input in = think(self, seen, match.world());
    if (match.owns(Slot::Plasma)) in.selected = Slot::Plasma;
    return in;
  }

  std::optional<std::size_t> aiming_at() const { return engaged_; }

  std::size_t target() const { return target_; }
  std::uint32_t targets_reached() const { return reached_; }

 private:
  std::uint64_t next_random();
  std::uint64_t next_aim_random();
  void pick_target(const PlayerState& self);
  std::optional<std::size_t> choose_enemy(const PlayerState& self, std::span<const SeenPlayer> others,
                                          const World& world, float& yaw_rad, float& pitch_rad);

  const Level* level_;
  std::uint64_t rng_;
  std::size_t target_ = 0;
  std::uint32_t reached_ = 0;
  std::uint32_t steps_on_target_ = 0;
  std::uint32_t steps_since_progress_ = 0;
  float best_distance_ = 0;
  std::uint16_t yaw_ = 0;
  std::int16_t pitch_ = 0;
  bool started_ = false;
  // aim (its own random sequence, so wandering is unchanged when no one is near)
  std::uint64_t aim_rng_;
  std::optional<std::size_t> seen_, engaged_;
  std::uint32_t seen_steps_ = 0;
  std::int32_t aim_error_yaw_ = 0, aim_error_pitch_ = 0;
  std::uint32_t aim_error_age_ = 0;
};

}  // namespace cosmic_frontier
