#include "cosmic_frontier/bot.hpp"

#include <Jolt/Jolt.h>

#include <Jolt/Math/Trigonometry.h>

#include <cmath>
#include <algorithm>
#include <cstdlib>

namespace cosmic_frontier {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kReachedMetres = 1.0f;
constexpr std::int32_t kMaxTurnPerStep = 1200;  // about 400 degrees a second
constexpr std::int32_t kWalkWithin = 5461;      // walk when within 30 degrees of the target
constexpr std::uint32_t kJumpAfterSteps = 45;   // no progress for this long: jump
constexpr std::uint32_t kGiveUpSteps = 600;     // ten seconds on one target: choose another

// Aim.
constexpr float kSightRange = 40.0f;            // metres
constexpr std::uint32_t kReactionSteps = 15;    // a quarter second from seeing to shooting
constexpr std::int32_t kAimTurnPerStep = 700;   // about 230 degrees a second
constexpr std::int32_t kFireWithin = 600;       // aim within about 3 degrees: fire
constexpr std::int32_t kAimErrorMax = 330;      // the aim wanders up to about 1.8 degrees
constexpr std::uint32_t kAimErrorSteps = 20;    // a new wander every third of a second
constexpr float kChest = 1.2f;                  // aim this high above the feet

std::int32_t clamp_turn(std::int32_t diff, std::int32_t max) { return diff > max ? max : diff < -max ? -max : diff; }

std::int32_t radians_to_yaw_units(float r) {
  return static_cast<std::int32_t>(std::lround(r * (kYawUnitsPerTurn / (2.0f * kPi))));
}

float horizontal_distance(const PlayerState& p, const LevelSpawn& s, float& dx, float& dz) {
  dx = s.pos[0] * 0.01f - p.pos[0];
  dz = s.pos[2] * 0.01f - p.pos[2];
  return std::sqrt(dx * dx + dz * dz);
}

}  // namespace

std::vector<SeenPlayer> seen_players(const ClientMatch& match) {
  std::vector<SeenPlayer> out;
  if (match.state() != ClientMatch::State::Playing || match.down()) return out;
  for (std::size_t s = 0; s < match.seats(); ++s)
    if (auto p = match.other(s)) out.push_back({s, *p});
  return out;
}

WanderBot::WanderBot(std::uint64_t seed, const Level& level)
    : level_(&level), rng_(seed), aim_rng_(seed ^ 0x5eed5eed5eed5eedull) {}

std::uint64_t WanderBot::next_aim_random() {
  std::uint64_t z = (aim_rng_ += 0x9e3779b97f4a7c15ull);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

std::optional<std::size_t> WanderBot::choose_enemy(const PlayerState& self, std::span<const SeenPlayer> others,
                                                   const World& world, float& yaw_rad, float& pitch_rad) {
  const float eye[3] = {self.pos[0], self.pos[1] + kEyeHeight, self.pos[2]};
  std::optional<std::size_t> best;
  float best_d = kSightRange;
  for (const SeenPlayer& o : others) {
    const float dx = o.state.pos[0] - eye[0], dy = o.state.pos[1] + kChest - eye[1], dz = o.state.pos[2] - eye[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (d >= best_d || d < 0.01f) continue;
    const float dir[3] = {dx / d, dy / d, dz / d};
    if (world.level_ray(eye, dir, d) < d - 0.05f) continue;  // a wall in the way
    best_d = d;
    best = o.seat;
    yaw_rad = JPH::ATan2(-dx, -dz);
    pitch_rad = JPH::ATan2(dy, std::sqrt(dx * dx + dz * dz));
  }
  return best;
}

Input WanderBot::think(const PlayerState& self) { return think(self, {}, nullptr); }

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

Input WanderBot::think(const PlayerState& self, std::span<const SeenPlayer> others, const World* world) {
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

  // The direction to the wander target. yaw 0 looks along -Z and turns left
  // with increasing yaw, so the yaw facing (dx, dz) is atan2(-dx, -dz).
  const float want_rad = JPH::ATan2(-dx, -dz);
  auto want = static_cast<std::int32_t>(std::lround(want_rad * (kYawUnitsPerTurn / (2.0f * kPi))));

  // Someone in sight?
  float enemy_yaw = 0, enemy_pitch = 0;
  std::optional<std::size_t> enemy;
  if (world && !others.empty()) enemy = choose_enemy(self, others, *world, enemy_yaw, enemy_pitch);
  if (enemy != seen_) {
    seen_ = enemy;
    seen_steps_ = 0;
  } else if (enemy) {
    ++seen_steps_;
  }
  engaged_ = enemy;

  Input in;
  if (!enemy) {
    // Wander: turn towards the target and walk when facing it.
    std::int32_t diff = static_cast<std::int16_t>(static_cast<std::uint16_t>(want - yaw_));  // -32768..32767
    yaw_ = static_cast<std::uint16_t>(yaw_ + clamp_turn(diff, kMaxTurnPerStep));
    pitch_ = static_cast<std::int16_t>(pitch_ - clamp_turn(pitch_, kAimTurnPerStep));  // level the view
    if (std::abs(diff) <= kWalkWithin) in.buttons |= kForward;
  } else {
    // Aim at the enemy's chest, with a wandering error, at a limited speed.
    if (aim_error_age_++ % kAimErrorSteps == 0) {
      aim_error_yaw_ = static_cast<std::int32_t>(next_aim_random() % (2 * kAimErrorMax + 1)) - kAimErrorMax;
      aim_error_pitch_ = static_cast<std::int32_t>(next_aim_random() % (kAimErrorMax + 1)) - kAimErrorMax / 2;
    }
    const std::int32_t aim_yaw = radians_to_yaw_units(enemy_yaw) + aim_error_yaw_;
    const std::int32_t aim_pitch =
        std::clamp<std::int32_t>(radians_to_yaw_units(enemy_pitch) + aim_error_pitch_, -kPitchLimit, kPitchLimit);
    const std::int32_t dyaw = static_cast<std::int16_t>(static_cast<std::uint16_t>(aim_yaw - yaw_));
    const std::int32_t dpitch = aim_pitch - pitch_;
    yaw_ = static_cast<std::uint16_t>(yaw_ + clamp_turn(dyaw, kAimTurnPerStep));
    pitch_ = static_cast<std::int16_t>(pitch_ + clamp_turn(dpitch, kAimTurnPerStep));
    if (seen_steps_ >= kReactionSteps && std::abs(dyaw) <= kFireWithin && std::abs(dpitch) <= kFireWithin)
      in.buttons |= kFire;
    // Keep walking towards the wander target, with the keys that point there
    // relative to where the bot is looking (eight directions).
    const auto rel = static_cast<std::int16_t>(static_cast<std::uint16_t>(want - yaw_));
    const int sector = ((static_cast<int>(rel) + 4096 + 65536) / 8192) % 8;  // 0 ahead, 2 left, 4 behind, 6 right
    static constexpr std::uint8_t kKeys[8] = {kForward,       kForward | kLeft, kLeft,  kBack | kLeft,
                                              kBack,          kBack | kRight,   kRight, kForward | kRight};
    in.buttons |= kKeys[sector];
  }
  in.yaw = yaw_;
  in.pitch = pitch_;
  if (steps_since_progress_ >= kJumpAfterSteps && self.on_ground) {
    in.buttons |= kJump;
    steps_since_progress_ = kJumpAfterSteps / 2;
  }
  return in;
}

}  // namespace cosmic_frontier
