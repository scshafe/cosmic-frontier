#pragma once

// Shooting, milestone 4 (docs/design.md, decisions 4 and 10, and "Shots: the
// server rewinds"): the rifle's numbers, where a shot starts and points, and
// the shot's line against a player's capsule. The server decides every hit;
// a client uses the same numbers only to show its own shots at once.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "cosmic_frontier/level.hpp"
#include "cosmic_frontier/world.hpp"

namespace cosmic_frontier {

inline constexpr int kMaxHealth = 100;

// Trial settings for the Box Room.
inline constexpr int kPlasmaDamage = 60;
inline constexpr std::uint32_t kPlasmaCooldownSteps = 36;
inline constexpr float kPlasmaTravel = 24.0f * kStepSeconds;
inline constexpr unsigned kPlasmaLife = 2 * kStepsPerSecond;
inline constexpr unsigned kPickupReturn = 15 * kStepsPerSecond;

// The rifle: instant hit, 6 shots a second while the button is held, five
// body hits or three head hits to take a player down.
inline constexpr int kRifleDamage = 20;
inline constexpr int kRifleHeadDamage = 40;
inline constexpr std::uint32_t kRifleCooldownSteps = 10;
inline constexpr float kRifleRange = 200.0f;  // metres
inline constexpr float kHeadFrom = 1.4f;      // a hit this high above the feet or higher is a head hit

inline constexpr std::uint32_t kRespawnSteps = 3 * kStepsPerSecond;  // decision 3: 3 seconds
// Decision 10: a shot is judged against the targets as the shooter saw them,
// at most 250 ms before the step it was fired at.
inline constexpr std::uint32_t kRewindLimitSteps = kStepsPerSecond / 4;
inline constexpr int kViewDelayPerStep = 8;  // Input::view_delay units in one step

// The unit vector a look direction points along.
std::array<float, 3> aim_direction(std::uint16_t yaw, std::int16_t pitch);
// Where a player's shots start: their eye.
std::array<float, 3> eye_position(const PlayerState& p);

struct CapsuleHit {
  float distance = 0;
  bool head = false;
};
// The ray from origin along dir (unit) against a standing player capsule
// whose feet are at `feet`, within max_distance. A ray that starts inside the
// capsule hits at distance 0.
std::optional<CapsuleHit> ray_capsule(const std::array<float, 3>& origin, const std::array<float, 3>& dir,
                                      float max_distance, const std::array<float, 3>& feet);

// Decision 3: the spawn point farthest from every other living player (the
// largest distance to the nearest of them); `fallback` when there are none.
std::size_t farthest_spawn(const Level& level, std::span<const std::array<float, 3>> others, std::size_t fallback);

}  // namespace cosmic_frontier
