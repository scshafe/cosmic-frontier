#include "cosmic_frontier/bot.hpp"

#include <Jolt/Jolt.h>

#include <Jolt/Math/Trigonometry.h>

#include <cmath>
#include <cstdlib>

namespace cosmic_frontier {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kReachedMetres = 1.0f;
constexpr std::int32_t kMaxTurnPerStep = 1200;  // about 400 degrees a second
constexpr std::int32_t kWalkWithin = 5461;      // walk when within 30 degrees of the target
constexpr std::uint32_t kJumpAfterSteps = 45;   // no progress for this long: jump
constexpr std::uint32_t kGiveUpSteps = 600;     // ten seconds on one target: choose another

float horizontal_distance(const PlayerState& p, const LevelSpawn& s, float& dx, float& dz) {
  dx = s.pos[0] * 0.01f - p.pos[0];
  dz = s.pos[2] * 0.01f - p.pos[2];
  return std::sqrt(dx * dx + dz * dz);
}

}  // namespace

WanderBot::WanderBot(std::uint64_t seed, const Level& level) : level_(&level), rng_(seed) {}

std::uint64_t WanderBot::next_random() {
  // splitmix64
  std::uint64_t z = (rng_ += 0x9e3779b97f4a7c15ull);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

void WanderBot::pick_target(const PlayerState& self) {
  const std::size_t n = level_->spawns.size();
  float dx, dz;
  for (int tries = 0; tries < 8; ++tries) {
    target_ = static_cast<std::size_t>(next_random() % n);
    if (n == 1 || horizontal_distance(self, level_->spawns[target_], dx, dz) > 2.0f * kReachedMetres) break;
  }
  steps_on_target_ = 0;
  steps_since_progress_ = 0;
  best_distance_ = horizontal_distance(self, level_->spawns[target_], dx, dz);
}

Input WanderBot::think(const PlayerState& self) {
  float dx, dz;
  if (!started_) {
    started_ = true;
    yaw_ = self.yaw;
    pick_target(self);
  }
  float dist = horizontal_distance(self, level_->spawns[target_], dx, dz);
  if (dist < kReachedMetres) {
    ++reached_;
    pick_target(self);
    dist = horizontal_distance(self, level_->spawns[target_], dx, dz);
  } else if (steps_on_target_ >= kGiveUpSteps) {
    pick_target(self);
    dist = horizontal_distance(self, level_->spawns[target_], dx, dz);
  }
  ++steps_on_target_;
  if (dist < best_distance_ - 0.25f) {
    best_distance_ = dist;
    steps_since_progress_ = 0;
  } else {
    ++steps_since_progress_;
  }

  // Turn towards the target. yaw 0 looks along -Z and turns left with
  // increasing yaw, so the yaw facing (dx, dz) is atan2(-dx, -dz).
  const float want_rad = JPH::ATan2(-dx, -dz);
  auto want = static_cast<std::int32_t>(std::lround(want_rad * (kYawUnitsPerTurn / (2.0f * kPi))));
  std::int32_t diff = static_cast<std::int16_t>(static_cast<std::uint16_t>(want - yaw_));  // -32768..32767
  std::int32_t turn = diff > kMaxTurnPerStep ? kMaxTurnPerStep : diff < -kMaxTurnPerStep ? -kMaxTurnPerStep : diff;
  yaw_ = static_cast<std::uint16_t>(yaw_ + turn);

  Input in;
  in.yaw = yaw_;
  in.pitch = 0;
  if (std::abs(diff) <= kWalkWithin) in.buttons |= kForward;
  if (steps_since_progress_ >= kJumpAfterSteps && self.on_ground) {
    in.buttons |= kJump;
    steps_since_progress_ = kJumpAfterSteps / 2;
  }
  return in;
}

}  // namespace cosmic_frontier
