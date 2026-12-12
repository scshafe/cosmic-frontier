#include "cosmic_frontier/combat.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cosmic_frontier {
namespace {

constexpr float kPi = 3.14159265358979323846f;

float dot(const std::array<float, 3>& a, const std::array<float, 3>& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

// The smallest t >= 0 with |origin + t dir - centre| = r, if any (0 inside).
std::optional<float> ray_sphere(const std::array<float, 3>& o, const std::array<float, 3>& d,
                                const std::array<float, 3>& c, float r) {
  const std::array<float, 3> m{o[0] - c[0], o[1] - c[1], o[2] - c[2]};
  const float b = dot(m, d);
  const float k = dot(m, m) - r * r;
  if (k <= 0) return 0.0f;  // inside
  if (b > 0) return std::nullopt;  // outside and pointing away
  const float disc = b * b - k;
  if (disc < 0) return std::nullopt;
  return -b - std::sqrt(disc);
}

}  // namespace

std::array<float, 3> aim_direction(std::uint16_t yaw, std::int16_t pitch) {
  float fx = 0, fz = 0;
  yaw_forward(yaw, fx, fz);
  const float p = static_cast<float>(pitch) * (kPi / 2) / static_cast<float>(kPitchLimit);
  const float c = std::cos(p);
  return {fx * c, std::sin(p), fz * c};
}

std::array<float, 3> eye_position(const PlayerState& p) { return {p.pos[0], p.pos[1] + kEyeHeight, p.pos[2]}; }

std::optional<CapsuleHit> ray_capsule(const std::array<float, 3>& o, const std::array<float, 3>& d, float max_distance,
                                      const std::array<float, 3>& feet) {
  const float r = kPlayerRadius;
  const float y0 = feet[1] + r, y1 = feet[1] + kPlayerHeight - r;  // the axis segment
  float best = std::numeric_limits<float>::infinity();
  // The side: the vertical cylinder around the axis, between y0 and y1.
  const float ox = o[0] - feet[0], oz = o[2] - feet[2];
  const float a = d[0] * d[0] + d[2] * d[2];
  const float b = ox * d[0] + oz * d[2];
  const float k = ox * ox + oz * oz - r * r;
  if (k <= 0 && o[1] >= y0 && o[1] <= y1) {
    best = 0;  // inside the cylinder part
  } else if (a > 1e-12f) {
    const float disc = b * b - a * k;
    if (disc >= 0) {
      const float t = (-b - std::sqrt(disc)) / a;
      const float y = o[1] + t * d[1];
      if (t >= 0 && y >= y0 && y <= y1) best = t;
    }
  }
  // The two ends.
  for (float cy : {y0, y1})
    if (auto t = ray_sphere(o, d, {feet[0], cy, feet[2]}, r)) best = std::min(best, *t);
  if (!(best <= max_distance)) return std::nullopt;
  const float hit_y = o[1] + best * d[1];
  return CapsuleHit{best, hit_y - feet[1] >= kHeadFrom};
}

std::size_t farthest_spawn(const Level& level, std::span<const std::array<float, 3>> others, std::size_t fallback) {
  if (others.empty() || level.spawns.empty()) return fallback % std::max<std::size_t>(1, level.spawns.size());
  std::size_t best = 0;
  float best_d = -1;
  for (std::size_t i = 0; i < level.spawns.size(); ++i) {
    const auto& sp = level.spawns[i];
    float nearest = std::numeric_limits<float>::infinity();
    for (const auto& o : others) {
      const float dx = sp.pos[0] * 0.01f - o[0], dy = sp.pos[1] * 0.01f - o[1], dz = sp.pos[2] * 0.01f - o[2];
      nearest = std::min(nearest, dx * dx + dy * dy + dz * dz);
    }
    if (nearest > best_d) {
      best_d = nearest;
      best = i;
    }
  }
  return best;
}

}  // namespace cosmic_frontier
