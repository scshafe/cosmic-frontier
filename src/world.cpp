#include "cosmic_frontier/world.hpp"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Math/Trigonometry.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace cosmic_frontier {
namespace {

using namespace JPH;

constexpr float kPi = 3.14159265358979323846f;

namespace layers {
constexpr ObjectLayer kStatic = 0;
constexpr ObjectLayer kMoving = 1;
}  // namespace layers

class BroadPhaseLayers final : public BroadPhaseLayerInterface {
 public:
  uint GetNumBroadPhaseLayers() const override { return 2; }
  BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer layer) const override {
    return BroadPhaseLayer(static_cast<BroadPhaseLayer::Type>(layer));
  }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char* GetBroadPhaseLayerName(BroadPhaseLayer layer) const override {
    return layer.GetValue() == 0 ? "static" : "moving";
  }
#endif
};

class ObjectVsBroadPhase final : public ObjectVsBroadPhaseLayerFilter {
 public:
  bool ShouldCollide(ObjectLayer a, BroadPhaseLayer b) const override {
    return a == layers::kMoving || b.GetValue() == layers::kMoving;
  }
};

class ObjectPairs final : public ObjectLayerPairFilter {
 public:
  bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override {
    return a == layers::kMoving || b == layers::kMoving;
  }
};

void jolt_trace(const char*, ...) {}

void init_jolt_once() {
  static std::once_flag once;
  std::call_once(once, [] {
    RegisterDefaultAllocator();
    Trace = jolt_trace;
    Factory::sInstance = new Factory();
    RegisterTypes();
  });
}

float quantise(float v, float quantum) { return std::round(v / quantum) * quantum; }

float yaw_radians(std::uint16_t yaw) { return static_cast<float>(yaw) * (2.0f * kPi / kYawUnitsPerTurn); }

Quat box_rotation(const LevelBox& b) {
  auto rad = [](std::int16_t deg) { return DegreesToRadians(static_cast<float>(deg)); };
  return Quat::sRotation(Vec3::sAxisY(), rad(b.yaw)) * Quat::sRotation(Vec3::sAxisX(), rad(b.pitch)) *
         Quat::sRotation(Vec3::sAxisZ(), rad(b.roll));
}

Vec3 move_towards(Vec3 from, Vec3 to, float max_delta) {
  Vec3 d = to - from;
  float len = d.Length();
  if (len <= max_delta || len == 0.0f) return to;
  return from + d * (max_delta / len);
}

// Offsets for players sharing a spawn point, in metres (x, z).
constexpr float kSpread[9][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}};

}  // namespace

void yaw_forward(std::uint16_t yaw, float& x, float& z) {
  float r = yaw_radians(yaw);
  x = -Sin(r);
  z = -Cos(r);
}

struct World::Impl {
  Level level;
  MoveTuning tuning;
  BroadPhaseLayers bp_layers;
  ObjectVsBroadPhase object_vs_bp;
  ObjectPairs object_pairs;
  PhysicsSystem physics;
  TempAllocatorImpl temp{1024 * 1024};
  RefConst<Shape> player_shape;
  CharacterVsCharacterCollisionSimple char_vs_char;
  std::vector<Ref<CharacterVirtual>> characters;
  std::vector<PlayerState> players;

  DefaultBroadPhaseLayerFilter bp_filter() const { return physics.GetDefaultBroadPhaseLayerFilter(layers::kMoving); }
  DefaultObjectLayerFilter layer_filter() const { return physics.GetDefaultLayerFilter(layers::kMoving); }

  RVec3 spawn_position(std::size_t seat) const {
    const std::size_t n = level.spawns.size();
    const LevelSpawn& sp = level.spawns[seat % n];
    const std::size_t k = seat / n;
    return RVec3(sp.pos[0] * 0.01f + kSpread[k % 9][0], sp.pos[1] * 0.01f + 2.5f * static_cast<float>(k / 9),
                 sp.pos[2] * 0.01f + kSpread[k % 9][1]);
  }
  std::uint16_t spawn_yaw(std::size_t seat) const {
    const LevelSpawn& sp = level.spawns[seat % level.spawns.size()];
    return static_cast<std::uint16_t>((static_cast<std::int32_t>(sp.yaw) * kYawUnitsPerTurn / 360) & 0xffff);
  }

  void read_back(std::size_t seat) {
    CharacterVirtual& c = *characters[seat];
    PlayerState& p = players[seat];
    RVec3 pos = c.GetPosition();
    Vec3 vel = c.GetLinearVelocity();
    for (int i = 0; i < 3; ++i) {
      p.pos[i] = pos[i];
      p.vel[i] = vel[i];
    }
    p.on_ground = c.GetGroundState() == CharacterBase::EGroundState::OnGround;
  }
};

World::World(const Level& level, std::size_t players, const MoveTuning& tuning)
    : impl_((init_jolt_once(), std::make_unique<Impl>())) {  // Jolt's allocator first
  if (players == 0 || players > kMaxPlayers) throw std::invalid_argument("players must be 1..64");
  if (level.spawns.empty()) throw std::invalid_argument("level has no spawn points");
  Impl& w = *impl_;
  w.level = level;
  w.tuning = tuning;
  w.physics.Init(static_cast<uint>(kMaxBoxes + 16), 0, 1024, 1024, w.bp_layers, w.object_vs_bp, w.object_pairs);
  w.physics.SetGravity(Vec3(0, -tuning.gravity, 0));

  // The static level, in file order (the order of world changes is part of
  // determinism).
  BodyInterface& bodies = w.physics.GetBodyInterfaceNoLock();
  for (const LevelBox& b : level.boxes) {
    if (!b.solid) continue;
    Vec3 half(b.size[0] * 0.005f, b.size[1] * 0.005f, b.size[2] * 0.005f);
    float radius = std::min(cDefaultConvexRadius, 0.5f * half.ReduceMin());
    BodyCreationSettings s(new BoxShape(half, radius),
                           RVec3(b.centre[0] * 0.01f, b.centre[1] * 0.01f, b.centre[2] * 0.01f), box_rotation(b),
                           EMotionType::Static, layers::kStatic);
    bodies.CreateAndAddBody(s, EActivation::DontActivate);
  }
  w.physics.OptimizeBroadPhase();

  const float half_cylinder = 0.5f * kPlayerHeight - kPlayerRadius;
  w.player_shape = RotatedTranslatedShapeSettings(Vec3(0, 0.5f * kPlayerHeight, 0), Quat::sIdentity(),
                                                  new CapsuleShape(half_cylinder, kPlayerRadius))
                       .Create()
                       .Get();

  w.players.resize(players);
  for (std::size_t seat = 0; seat < players; ++seat) {
    Ref<CharacterVirtualSettings> settings = new CharacterVirtualSettings();
    settings->mShape = w.player_shape;
    settings->mMaxSlopeAngle = DegreesToRadians(46.0f);
    settings->mSupportingVolume = Plane(Vec3::sAxisY(), -kPlayerRadius);
    settings->mID = CharacterID(static_cast<uint32>(seat + 1));  // the same in every process
    Ref<CharacterVirtual> c = new CharacterVirtual(settings, w.spawn_position(seat), Quat::sIdentity(), seat, &w.physics);
    c->SetCharacterVsCharacterCollision(&w.char_vs_char);
    w.char_vs_char.Add(c);
    w.characters.push_back(c);
    respawn(seat);
  }
}

World::~World() {
  if (impl_)
    for (std::size_t i = 0; i < impl_->characters.size(); ++i)
      if (impl_->players[i].active) impl_->char_vs_char.Remove(impl_->characters[i]);
}

std::size_t World::player_count() const { return impl_->players.size(); }
const PlayerState& World::player(std::size_t seat) const { return impl_->players.at(seat); }
const Level& World::level() const { return impl_->level; }

void World::step(std::span<const Input> inputs) {
  Impl& w = *impl_;
  if (inputs.size() != w.players.size()) throw std::invalid_argument("one input per player");
  for (std::size_t seat = 0; seat < w.players.size(); ++seat)
    if (w.players[seat].active) step_player(seat, inputs[seat]);
  ++steps_;
}

void World::step_player(std::size_t seat, const Input& in) {
  Impl& w = *impl_;
  const MoveTuning& t = w.tuning;
  CharacterVirtual& c = *w.characters.at(seat);
  PlayerState& p = w.players[seat];
  p.yaw = in.yaw;
  p.pitch = std::clamp<std::int16_t>(in.pitch, -kPitchLimit, kPitchLimit);

  float fx = 0, fz = 0;
  yaw_forward(in.yaw, fx, fz);
  const Vec3 forward(fx, 0, fz);
  const Vec3 right(-fz, 0, fx);
  Vec3 wish = forward * static_cast<float>(in.held(kForward) - in.held(kBack)) +
              right * static_cast<float>(in.held(kRight) - in.held(kLeft));
  if (!wish.IsNearZero()) wish = wish.Normalized();

  Vec3 vel = c.GetLinearVelocity();
  Vec3 horizontal(vel.GetX(), 0, vel.GetZ());
  float vertical = vel.GetY();
  const bool grounded = c.GetGroundState() == CharacterBase::EGroundState::OnGround && vertical <= 0.1f;
  horizontal = move_towards(horizontal, wish * t.walk_speed, (grounded ? t.ground_accel : t.air_accel) * kStepSeconds);
  if (grounded) {
    vertical = in.held(kJump) ? t.jump_speed : 0.0f;
  } else {
    vertical = std::max(vertical - t.gravity * kStepSeconds, -t.max_fall_speed);
  }
  // The boost: from the ground it lifts off; in the air it climbs, but never
  // faster than its rise speed. While already rising faster (a jump's start)
  // it does nothing and burns no fuel.
  p.boosting = in.held(kBoost) && p.fuel > 0 && vertical < t.boost_rise_speed;
  if (p.boosting) {
    vertical = std::min(vertical + t.boost_accel * kStepSeconds, t.boost_rise_speed);
    --p.fuel;
  } else if (grounded && p.fuel < kBoostFuelSteps) {
    ++p.fuel;
  }
  c.SetLinearVelocity(horizontal + Vec3(0, vertical, 0));
  CharacterVirtual::ExtendedUpdateSettings update;
  c.ExtendedUpdate(kStepSeconds, Vec3(0, -t.gravity, 0), update, w.bp_filter(), w.layer_filter(), {}, {}, w.temp);

  // Round to what the network carries, then find the contacts again at the
  // rounded position, so the player's state is exactly (position, velocity)
  // and a client that is sent it continues identically.
  RVec3 pos = c.GetPosition();
  Vec3 v = c.GetLinearVelocity();
  c.SetPosition(RVec3(quantise(pos.GetX(), kPositionQuantum), quantise(pos.GetY(), kPositionQuantum),
                      quantise(pos.GetZ(), kPositionQuantum)));
  c.SetLinearVelocity(Vec3(quantise(v.GetX(), kVelocityQuantum), quantise(v.GetY(), kVelocityQuantum),
                           quantise(v.GetZ(), kVelocityQuantum)));
  c.RefreshContacts(w.bp_filter(), w.layer_filter(), {}, {}, w.temp);
  w.read_back(seat);
  // Out of the level (a gap in it, or over a wall): back to the spawn point.
  if (p.pos[1] < kOutOfWorldY) respawn(seat);
}

void World::set_player(std::size_t seat, const PlayerState& s, bool contacts) {
  Impl& w = *impl_;
  CharacterVirtual& c = *w.characters.at(seat);
  PlayerState& p = w.players[seat];
  c.SetPosition(RVec3(s.pos[0], s.pos[1], s.pos[2]));
  c.SetLinearVelocity(Vec3(s.vel[0], s.vel[1], s.vel[2]));
  p.yaw = s.yaw;
  p.pitch = s.pitch;
  p.fuel = s.fuel;
  p.boosting = s.boosting;
  if (contacts) {
    c.RefreshContacts(w.bp_filter(), w.layer_filter(), {}, {}, w.temp);
    w.read_back(seat);
  } else {
    for (int i = 0; i < 3; ++i) {
      p.pos[i] = s.pos[i];
      p.vel[i] = s.vel[i];
    }
    p.on_ground = s.on_ground;
  }
}

void World::set_active(std::size_t seat, bool active) {
  Impl& w = *impl_;
  PlayerState& p = w.players.at(seat);
  if (p.active == active) return;
  p.active = active;
  if (active) {
    w.char_vs_char.Add(w.characters[seat]);
    respawn(seat);
  } else {
    w.char_vs_char.Remove(w.characters[seat]);
  }
}

void World::respawn(std::size_t seat) {
  Impl& w = *impl_;
  CharacterVirtual& c = *w.characters.at(seat);
  c.SetPosition(w.spawn_position(seat));
  c.SetLinearVelocity(Vec3::sZero());
  PlayerState& p = w.players[seat];
  p.yaw = w.spawn_yaw(seat);
  p.pitch = 0;
  p.fuel = kBoostFuelSteps;
  p.boosting = false;
  c.RefreshContacts(w.bp_filter(), w.layer_filter(), {}, {}, w.temp);
  w.read_back(seat);
}

void World::spawn_at(std::size_t seat, std::size_t spawn) {
  Impl& w = *impl_;
  CharacterVirtual& c = *w.characters.at(seat);
  const LevelSpawn& sp = w.level.spawns.at(spawn);
  c.SetPosition(RVec3(sp.pos[0] * 0.01f, sp.pos[1] * 0.01f, sp.pos[2] * 0.01f));
  c.SetLinearVelocity(Vec3::sZero());
  PlayerState& p = w.players[seat];
  p.yaw = static_cast<std::uint16_t>((static_cast<std::int32_t>(sp.yaw) * kYawUnitsPerTurn / 360) & 0xffff);
  p.pitch = 0;
  p.fuel = kBoostFuelSteps;
  p.boosting = false;
  c.RefreshContacts(w.bp_filter(), w.layer_filter(), {}, {}, w.temp);
  w.read_back(seat);
}

float World::level_ray(const float origin[3], const float dir[3], float max_distance) const {
  const Impl& w = *impl_;
  const RRayCast ray(RVec3(origin[0], origin[1], origin[2]),
                     Vec3(dir[0], dir[1], dir[2]) * max_distance);
  RayCastResult hit;
  if (w.physics.GetNarrowPhaseQueryNoLock().CastRay(ray, hit)) return hit.mFraction * max_distance;
  return max_distance;
}

std::uint64_t World::hash() const {
  std::uint64_t h = 14695981039346656037ull;
  auto mix = [&h](const void* data, std::size_t n) {
    const auto* b = static_cast<const unsigned char*>(data);
    for (std::size_t i = 0; i < n; ++i) {
      h ^= b[i];
      h *= 1099511628211ull;
    }
  };
  auto mix_float = [&mix](float f) {
    std::uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    if (f == 0.0f) u = 0;  // -0 and +0 are the same state
    mix(&u, sizeof u);
  };
  mix(&steps_, sizeof steps_);
  for (const PlayerState& p : impl_->players) {
    for (float f : p.pos) mix_float(f);
    for (float f : p.vel) mix_float(f);
    mix(&p.yaw, sizeof p.yaw);
    mix(&p.pitch, sizeof p.pitch);
    const std::uint8_t g = static_cast<std::uint8_t>((p.on_ground ? 1 : 0) | (p.active ? 2 : 0));
    mix(&g, 1);
  }
  return h;
}

}  // namespace cosmic_frontier
