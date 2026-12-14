#include "cosmic_frontier/client/game_client.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "cosmic_frontier/combat.hpp"

namespace cosmic_frontier::client {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kMaxPitch = 89.0f * kPi / 180.0f;

std::array<float, 4> rgb(std::uint32_t c, float a = 1.0f) {
  return {static_cast<float>((c >> 16) & 0xff) / 255.0f, static_cast<float>((c >> 8) & 0xff) / 255.0f,
          static_cast<float>(c & 0xff) / 255.0f, a};
}

// Suit colours by seat: original, chosen to read apart on the grey level.
constexpr std::uint32_t kSeatColours[8] = {0xe0623a, 0x3aa0e0, 0x8fd14f, 0xe0c23a,
                                           0xb05ee0, 0x3ad6c0, 0xe05e9c, 0xf0f0f0};

float yaw_radians(std::uint16_t yaw) { return static_cast<float>(yaw) * (2.0f * kPi / kYawUnitsPerTurn); }

void add_quad(Mesh& m, const std::array<float, 3>& n, const std::array<std::array<float, 3>, 4>& p) {
  const auto base = static_cast<std::uint16_t>(m.vertices.size() / 6);
  for (const auto& v : p) m.vertices.insert(m.vertices.end(), {v[0], v[1], v[2], n[0], n[1], n[2]});
  m.indices.insert(m.indices.end(), {base, static_cast<std::uint16_t>(base + 1), static_cast<std::uint16_t>(base + 2),
                                     base, static_cast<std::uint16_t>(base + 2), static_cast<std::uint16_t>(base + 3)});
}

}  // namespace

Mesh cube_mesh() {
  Mesh m;
  const float h = 0.5f;
  // Each face counter-clockwise seen from outside.
  add_quad(m, {1, 0, 0}, {{{h, -h, h}, {h, -h, -h}, {h, h, -h}, {h, h, h}}});
  add_quad(m, {-1, 0, 0}, {{{-h, -h, -h}, {-h, -h, h}, {-h, h, h}, {-h, h, -h}}});
  add_quad(m, {0, 1, 0}, {{{-h, h, h}, {h, h, h}, {h, h, -h}, {-h, h, -h}}});
  add_quad(m, {0, -1, 0}, {{{-h, -h, -h}, {h, -h, -h}, {h, -h, h}, {-h, -h, h}}});
  add_quad(m, {0, 0, 1}, {{{-h, -h, h}, {h, -h, h}, {h, h, h}, {-h, h, h}}});
  add_quad(m, {0, 0, -1}, {{{h, -h, -h}, {-h, -h, -h}, {-h, h, -h}, {h, h, -h}}});
  return m;
}

Mesh capsule_mesh(int segments, int rings) {
  // A capsule of the player's size standing on the origin: a cylinder and two
  // hemispheres, smooth normals.
  Mesh m;
  const float r = kPlayerRadius;
  const float bottom = r, top = kPlayerHeight - r;  // sphere centres
  // Latitude rows from the bottom pole to the top pole.
  struct Row {
    float y, radius, ny, nr;
  };
  std::vector<Row> rows;
  for (int i = 0; i <= rings; ++i) {  // bottom hemisphere, pole to equator
    const float a = -kPi / 2 + (kPi / 2) * static_cast<float>(i) / static_cast<float>(rings);
    rows.push_back({bottom + r * std::sin(a), r * std::cos(a), std::sin(a), std::cos(a)});
  }
  for (int i = 0; i <= rings; ++i) {  // top hemisphere, equator to pole
    const float a = (kPi / 2) * static_cast<float>(i) / static_cast<float>(rings);
    rows.push_back({top + r * std::sin(a), r * std::cos(a), std::sin(a), std::cos(a)});
  }
  const int cols = segments + 1;
  for (const Row& row : rows)
    for (int j = 0; j < cols; ++j) {
      const float t = 2 * kPi * static_cast<float>(j) / static_cast<float>(segments);
      const float cx = std::cos(t), sz = std::sin(t);
      m.vertices.insert(m.vertices.end(), {row.radius * cx, row.y, row.radius * sz, row.nr * cx, row.ny, row.nr * sz});
    }
  for (std::size_t i = 0; i + 1 < rows.size(); ++i)
    for (int j = 0; j < segments; ++j) {
      const auto a = static_cast<std::uint16_t>(i * static_cast<std::size_t>(cols) + static_cast<std::size_t>(j));
      const auto b = static_cast<std::uint16_t>(a + cols);
      m.indices.insert(m.indices.end(), {a, b, static_cast<std::uint16_t>(a + 1), static_cast<std::uint16_t>(a + 1), b,
                                         static_cast<std::uint16_t>(b + 1)});
    }
  return m;
}

std::vector<Instance> level_boxes(const Level& level) {
  std::vector<Instance> out;
  for (const LevelBox& b : level.boxes) {
    const float deg = kPi / 180.0f;
    Instance i;
    i.model = translation(b.centre[0] * 0.01f, b.centre[1] * 0.01f, b.centre[2] * 0.01f) *
              rotation_y(static_cast<float>(b.yaw) * deg) * rotation_x(static_cast<float>(b.pitch) * deg) *
              rotation_z(static_cast<float>(b.roll) * deg) *
              scaling(b.size[0] * 0.01f, b.size[1] * 0.01f, b.size[2] * 0.01f);
    i.color = rgb(b.rgb);
    out.push_back(i);
  }
  return out;
}

std::string seat_name(std::size_t seat) {
  static const char* const kNames[8] = {"Orange", "Blue", "Green", "Yellow", "Violet", "Teal", "Pink", "White"};
  std::string name = kNames[seat % 8];
  if (seat >= 8) name += " " + std::to_string(seat / 8 + 1);
  return name;
}

namespace {

constexpr Micros kTracerLife = 80'000;
constexpr Micros kMuzzleLife = 45'000;
constexpr Micros kMarkerLife = 160'000;
constexpr Micros kHurtLife = 320'000;
constexpr Micros kFeedLife = 6'000'000;
constexpr std::size_t kFeedLines = 5;
const std::array<float, 3> kMuzzleInView{0.16f, -0.15f, -0.82f};  // right, down, ahead of the eye

void set_scene(RenderFrame& f) {
  f.sky = {0.035f, 0.045f, 0.08f};
  f.fog_density = 0.012f;
  const float l = std::sqrt(0.4f * 0.4f + 1.0f + 0.3f * 0.3f);
  f.light_dir = {-0.4f / l, -1.0f / l, -0.3f / l};
}

void launcher(RenderFrame& f, const Mat4& pose) {
  f.boxes.push_back({pose * scaling(0.13f, 0.14f, 0.55f), rgb(0x42345a)});
  for (float z : {-0.22f, -0.12f, -0.02f})
    f.boxes.push_back({pose * translation(0, 0, z) * scaling(0.15f, 0.16f, 0.035f), rgb(0x50ffde), 1});
}

void add_player(RenderFrame& f, std::size_t seat, const float pos[3], std::uint16_t yaw_units, bool boosting,
                Slot selected = Slot::Rifle) {
  const Mat4 body = translation(pos[0], pos[1], pos[2]) * rotation_y(yaw_radians(yaw_units));
  f.capsules.push_back({body, rgb(kSeatColours[seat % 8])});
  // A dark visor on the front of the head, so others can see where you face,
  // a rifle held at the right hip, and the jetpack on the back.
  f.boxes.push_back({body * translation(0, 1.52f, -0.30f) * scaling(0.48f, 0.16f, 0.22f), rgb(0x10161e)});
  const auto held = body * translation(0.30f, 1.15f, -0.45f);
  if (selected == Slot::Plasma) launcher(f, held);
  else f.boxes.push_back({held * scaling(0.08f, 0.10f, 0.70f), rgb(0x2a2f36)});
  f.boxes.push_back({body * translation(0, 1.10f, 0.42f) * scaling(0.40f, 0.48f, 0.16f), rgb(0x3a4048)});
  if (boosting) {  // its flame, below the pack
    Instance flame{body * translation(0, 0.62f, 0.44f) * scaling(0.16f, 0.48f, 0.10f), rgb(0xffa040), 1.0f};
    f.boxes.push_back(flame);
  }
}


std::array<float, 3> transform_point(const Mat4& m, const std::array<float, 3>& p) {
  const auto r = m * std::array<float, 4>{p[0], p[1], p[2], 1};
  return {r[0], r[1], r[2]};
}

// A thin glowing box from a to b.
Instance beam(const std::array<float, 3>& a, const std::array<float, 3>& b, float thickness,
              const std::array<float, 4>& color, float glow) {
  std::array<float, 3> d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
  Instance i;
  i.color = color;
  i.glow = glow;
  if (len < 1e-4f) {
    i.model = translation(a[0], a[1], a[2]) * scaling(0, 0, 0);
    return i;
  }
  for (float& v : d) v /= len;
  // A basis whose z is the beam's direction.
  std::array<float, 3> up = std::fabs(d[1]) > 0.99f ? std::array<float, 3>{1, 0, 0} : std::array<float, 3>{0, 1, 0};
  std::array<float, 3> x{up[1] * d[2] - up[2] * d[1], up[2] * d[0] - up[0] * d[2], up[0] * d[1] - up[1] * d[0]};
  const float xl = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
  for (float& v : x) v /= xl;
  const std::array<float, 3> y{d[1] * x[2] - d[2] * x[1], d[2] * x[0] - d[0] * x[2], d[0] * x[1] - d[1] * x[0]};
  Mat4 basis = Mat4::identity();
  for (int r = 0; r < 3; ++r) {
    basis.at(r, 0) = x[static_cast<std::size_t>(r)];
    basis.at(r, 1) = y[static_cast<std::size_t>(r)];
    basis.at(r, 2) = d[static_cast<std::size_t>(r)];
  }
  i.model = translation((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2) * basis *
            scaling(thickness, thickness, len);
  return i;
}

// The 2D layer: rectangles given in points from the screen's centre,
// turned by `angle`, converted to normalised device coordinates.
class Overlay {
 public:
  Overlay(std::vector<OverlayVertex>& out, float width, float height)
      : out_(out), sx_(2.0f / std::max(1.0f, width)), sy_(2.0f / std::max(1.0f, height)), w_(width), h_(height) {}
  void rect(float cx, float cy, float w, float h, float angle, const std::array<float, 4>& c) {
    const float ca = std::cos(angle), sa = std::sin(angle);
    std::array<std::array<float, 2>, 4> p{};
    const float hx = w / 2, hy = h / 2;
    const float corners[4][2] = {{-hx, -hy}, {hx, -hy}, {hx, hy}, {-hx, hy}};
    for (int i = 0; i < 4; ++i) {
      const float x = corners[i][0] * ca - corners[i][1] * sa + cx;
      const float y = corners[i][0] * sa + corners[i][1] * ca + cy;
      p[static_cast<std::size_t>(i)] = {x * sx_, y * sy_};
    }
    for (int k : {0, 1, 2, 0, 2, 3})
      out_.push_back({p[static_cast<std::size_t>(k)][0], p[static_cast<std::size_t>(k)][1], c[0], c[1], c[2], c[3]});
  }
  void fill(const std::array<float, 4>& c) { rect(0, 0, w_, h_, 0, c); }
  // From the bottom-left corner, in points.
  void corner_rect(float x, float y, float w, float h, const std::array<float, 4>& c) {
    rect(-w_ / 2 + x + w / 2, -h_ / 2 + y + h / 2, w, h, 0, c);
  }

 private:
  std::vector<OverlayVertex>& out_;
  float sx_, sy_, w_, h_;
};

void crosshair(Overlay& o, float alpha) {
  const std::array<float, 4> c{1, 1, 1, alpha};
  const float gap = 5, len = 7, thick = 2;
  o.rect(0, gap + len / 2, thick, len, 0, c);
  o.rect(0, -gap - len / 2, thick, len, 0, c);
  o.rect(gap + len / 2, 0, len, thick, 0, c);
  o.rect(-gap - len / 2, 0, len, thick, 0, c);
}

void health_bar(Overlay& o, int health) {
  const float w = 180, h = 10;
  o.corner_rect(24, 24, w + 4, h + 4, {0, 0, 0, 0.45f});
  const float f = static_cast<float>(std::clamp(health, 0, kMaxHealth)) / kMaxHealth;
  const std::array<float, 4> c{0.95f - 0.6f * f, 0.25f + 0.6f * f, 0.25f, 0.9f};
  if (f > 0) o.corner_rect(26, 26, w * f, h, c);
}

void fuel_bar(Overlay& o, int fuel) {
  const float w = 180, h = 6;
  o.corner_rect(24, 42, w + 4, h + 4, {0, 0, 0, 0.45f});
  const float f = static_cast<float>(std::clamp(fuel, 0, static_cast<int>(kBoostFuelSteps))) / kBoostFuelSteps;
  if (f > 0) o.corner_rect(26, 44, w * f, h, {0.35f, 0.75f, 1.0f, 0.9f});
}

void hit_marker(Overlay& o, float alpha, bool head) {
  const std::array<float, 4> c =
      head ? std::array<float, 4>{1.0f, 0.35f, 0.3f, alpha} : std::array<float, 4>{1, 1, 1, alpha};
  const float r = 11, len = 8, thick = 2.5f;
  for (int k = 0; k < 4; ++k) {
    const float ang = kPi / 4 + static_cast<float>(k) * kPi / 2;
    o.rect(std::cos(ang) * r, std::sin(ang) * r, len, thick, ang, c);
  }
}

// The rifle held in view (cam: view space to world), and its flash.
void add_view_rifle(RenderFrame& f, const Mat4& cam, bool flash) {
  f.boxes.push_back({cam * translation(0.16f, -0.16f, -0.53f) * scaling(0.04f, 0.05f, 0.56f), rgb(0x2a2f36)});
  f.boxes.push_back({cam * translation(0.16f, -0.125f, -0.42f) * scaling(0.018f, 0.025f, 0.12f), rgb(0x3d444d)});
  if (flash)
    f.boxes.push_back({cam * translation(kMuzzleInView[0], kMuzzleInView[1], kMuzzleInView[2]) *
                           scaling(0.05f, 0.05f, 0.05f),
                       {1.0f, 0.9f, 0.6f, 1}, 1});
}

Instance tracer_beam(const std::array<float, 3>& from, const std::array<float, 3>& to, float a, bool own) {
  return beam(from, to, own ? 0.02f : 0.03f, {1.0f, 0.86f * a + 0.1f, 0.55f * a, 1}, 1);
}

float fade(Micros age, Micros life) {
  return age < 0 || age >= life ? 0.0f : 1.0f - static_cast<float>(age) / static_cast<float>(life);
}

std::uint16_t yaw_units_of(float yaw) {
  float turns = yaw / (2 * kPi);
  turns -= std::floor(turns);
  return static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(turns * kYawUnitsPerTurn)) & 0xffff);
}

std::int16_t pitch_units_of(float pitch) {
  return static_cast<std::int16_t>(
      std::clamp<long>(std::lround(pitch / (kPi / 2) * kPitchLimit), -kPitchLimit, kPitchLimit));
}

}  // namespace

RenderFrame level_preview(const Level& level, std::size_t spawn, float width, float height, bool action) {
  RenderFrame f;
  set_scene(f);
  f.boxes = level_boxes(level);
  const auto& sp = level.spawns.at(spawn % level.spawns.size());
  const float yaw = static_cast<float>(sp.yaw) * kPi / 180.0f;
  const float feet[3] = {sp.pos[0] * 0.01f - 4 * std::sin(yaw), sp.pos[1] * 0.01f, sp.pos[2] * 0.01f - 4 * std::cos(yaw)};
  add_player(f, 1, feet, yaw_units_of(yaw + kPi), action);
  f.eye = {sp.pos[0] * 0.01f, sp.pos[1] * 0.01f + kEyeHeight, sp.pos[2] * 0.01f};
  const float pitch = -0.08f;
  const float aspect = width / std::max(1.0f, height);
  f.view_proj = perspective(75.0f * kPi / 180.0f, aspect, 0.05f, 500.0f) * view_matrix(f.eye, yaw, pitch);
  Overlay o(f.overlay, width, height);
  if (action) {
    const Mat4 cam = translation(f.eye[0], f.eye[1], f.eye[2]) * rotation_y(yaw) * rotation_x(pitch);
    add_view_rifle(f, cam, true);
    f.boxes.push_back(
        tracer_beam(transform_point(cam, kMuzzleInView), {feet[0], feet[1] + 1.2f, feet[2]}, 1.0f, true));
  }
  crosshair(o, 0.85f);
  if (action) hit_marker(o, 1.0f, false);
  health_bar(o, action ? 60 : kMaxHealth);
  return f;
}

GameClient::GameClient(const Level& level, npk::transport::Link& link, const npk::transport::Address& server,
                       const Token& token, const GameClientConfig& config)
    : level_(level), config_(config), host_(link, server, level, token), level_boxes_(level_boxes(level)),
      server_text_(server.to_string()) {}

GameClient::GameClient(const Level& level, npk::transport::Link& link, const npk::transport::Address& server,
                       const LobbySeat& seat, const GameClientConfig& config)
    : level_(level), config_(config), host_(link, server, level, seat), level_boxes_(level_boxes(level)),
      server_text_(server.to_string()) {}

void GameClient::set_aim(float yaw, float pitch) {
  yaw_ = yaw;
  pitch_ = std::clamp(pitch, -kMaxPitch, kMaxPitch);
  aim_set_ = true;
}

Input GameClient::sample(const PlayerState& self) {
  Input in;
  if (held_[kKeyForward]) in.buttons |= kForward;
  if (held_[kKeyBack]) in.buttons |= kBack;
  if (held_[kKeyLeft]) in.buttons |= kLeft;
  if (held_[kKeyRight]) in.buttons |= kRight;
  if (held_[kKeyJump]) in.buttons |= kJump;
  if (held_[kKeyBoost]) in.buttons |= kBoost;
  if (fire_) in.buttons |= kFire;
  in.yaw = yaw_units_of(yaw_);
  in.pitch = pitch_units_of(pitch_);
  if (!host_.match().owns(selected_)) selected_ = Slot::Rifle;
  in.selected = selected_;
  const std::uint32_t step = host_.match().next_step();
  if (fire_ && !host_.match().down() && static_cast<std::int32_t>(step - next_own_fire_) >= 0) {
    if (selected_ == Slot::Plasma) {
      next_own_fire_ = step + kPlasmaCooldownSteps;
      muzzle_at_ = now_;
      cue(Sound::Plasma);
    } else {
      next_own_fire_ = step + kRifleCooldownSteps;
      own_shot(self, in);
    }
  }
  return in;
}

void GameClient::own_shot(const PlayerState& self, const Input& in) {
  // Where the line ends as this screen sees it: the level, or a player as drawn.
  const auto origin = eye_position(self);
  const auto dir = aim_direction(in.yaw, in.pitch);
  const ClientMatch& m = host_.match();
  float best = m.world() ? m.world()->level_ray(origin.data(), dir.data(), kRifleRange) : kRifleRange;
  for (std::size_t s = 0; s < m.seats(); ++s)
    if (auto o = m.other(s))
      if (auto h = ray_capsule(origin, dir, best, {o->pos[0], o->pos[1], o->pos[2]})) best = h->distance;
  const std::array<float, 3> end{origin[0] + dir[0] * best, origin[1] + dir[1] * best, origin[2] + dir[2] * best};
  tracers_.push_back({muzzle(), end, now_, true});
  muzzle_at_ = now_;
  cue(Sound::Shot, nullptr, 0.8f);
}

void GameClient::cue(Sound s, const std::array<float, 3>* from, float volume) {
  SoundCue c{s, volume, 0};
  if (from) {
    // Quieter with distance, and panned to the side it came from.
    const auto e = eye();
    const float dx = (*from)[0] - e[0], dy = (*from)[1] - e[1], dz = (*from)[2] - e[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    c.volume = volume / (1.0f + d / 8.0f);
    if (d > 0.01f) {
      const float rx = std::cos(yaw_), rz = -std::sin(yaw_);  // the view's right, horizontally
      c.pan = std::clamp((dx * rx + dz * rz) / d, -1.0f, 1.0f);
    }
  }
  if (sounds_.size() < 64) sounds_.push_back(c);
}

void GameClient::take_news() {
  ClientMatch& m = host_.match();
  const std::size_t me = m.seat();
  if (!m.owns(selected_)) selected_ = Slot::Rifle;
  auto bolts = m.bolts();
  for (const Bolt& b : bolts)
    if (b.shooter != me && std::none_of(visible_bolts_.begin(), visible_bolts_.end(),
                                        [&](const Bolt& old) { return old.id == b.id; }))
      cue(Sound::Plasma, &b.pos);
  visible_bolts_ = std::move(bolts);
  for (const ShotEvent& s : m.take_shots()) {
    auto o = m.other(s.shooter);
    if (!o) continue;
    const Mat4 body = translation(o->pos[0], o->pos[1], o->pos[2]) * rotation_y(yaw_radians(o->yaw));
    const auto from = transform_point(body, {0.30f, 1.15f, -0.80f});  // their rifle's muzzle
    tracers_.push_back({from, s.end, now_, false});
    cue(Sound::Shot, &from, 0.9f);
  }
  for (const GameEvent& e : m.take_events()) {
    if (e.type == EventType::Hit) {
      if (e.shooter == me) {
        marker_at_ = now_;
        marker_head_ = e.head;
        cue(e.head ? Sound::HeadHit : Sound::Hit);
      }
      if (e.victim == me) {
        hurt_at_ = now_;
        cue(Sound::Hurt);
      }
      continue;
    }
    // A take-down.
    std::string line;
    if (e.shooter == me) line = "You took down " + seat_name(e.victim);
    else if (e.victim == me) line = seat_name(e.shooter) + " took you down";
    else line = seat_name(e.shooter) + " took down " + seat_name(e.victim);
    if (e.head) line += " (head)";
    feed_.push_back({line, now_});
    while (feed_.size() > kFeedLines) feed_.pop_front();
    if (e.shooter == me) cue(Sound::TakeDown);
    if (e.victim == me) {
      downed_by_ = e.shooter;
      cue(Sound::Down);
    }
  }
  if (m.phase() != phase_seen_) {
    if (m.phase() == MatchPhase::Ended) {
      const auto w = winners(m.scores());
      cue(std::find(w.begin(), w.end(), me) != w.end() ? Sound::Won : Sound::Over);
      downed_by_.reset();
    }
    phase_seen_ = m.phase();
  }
  if (m.down() != was_down_) {
    if (was_down_) {
      cue(Sound::Back);
      downed_by_.reset();
      yaw_ = yaw_radians(m.own().yaw);  // back at a spawn point: face where it faces
      pitch_ = 0;
    }
    was_down_ = m.down();
  }
  std::erase_if(tracers_, [&](const Tracer& t) { return now_ - t.at >= kTracerLife; });
  while (!feed_.empty() && now_ - feed_.front().at >= kFeedLife) feed_.pop_front();
}

void GameClient::update(Micros now, const InputFrame& input) {
  now_ = now;
  held_ = input.held;
  show_board_ = input.scoreboard;
  fire_ = input.fire;
  auto& m = host_.match();
  if (input.select && m.owns(*input.select)) selected_ = *input.select;
  if (m.state() == ClientMatch::State::Playing && !aim_set_) {
    yaw_ = yaw_radians(m.own().yaw);  // start facing where the spawn point faces
    aim_set_ = true;
  }
  yaw_ -= input.mouse_dx * config_.sensitivity;
  pitch_ = std::clamp(pitch_ - input.mouse_dy * config_.sensitivity, -kMaxPitch, kMaxPitch);
  host_.update(now, [this](const PlayerState& self) { return sample(self); });
  if (m.state() == ClientMatch::State::Playing) take_news();
}

std::vector<SoundCue> GameClient::take_sounds() { return std::exchange(sounds_, {}); }

std::array<float, 3> GameClient::eye() const {
  const ClientMatch& m = host_.match();
  if (m.state() != ClientMatch::State::Playing) {
    const auto& sp = level_.spawns[0];
    return {sp.pos[0] * 0.01f, sp.pos[1] * 0.01f + kEyeHeight, sp.pos[2] * 0.01f};
  }
  const PlayerState& a = m.own_previous();
  const PlayerState& b = m.own();
  const auto t = m.down() ? 1.0f : static_cast<float>(m.step_fraction());
  std::array<float, 3> e{};
  for (int i = 0; i < 3; ++i) e[static_cast<std::size_t>(i)] = a.pos[i] + (b.pos[i] - a.pos[i]) * t;
  e[1] += m.down() ? 0.5f : kEyeHeight;  // down: the view sinks
  return e;
}

Mat4 GameClient::camera() const {
  const auto e = eye();
  return translation(e[0], e[1], e[2]) * rotation_y(yaw_) * rotation_x(pitch_);
}

std::array<float, 3> GameClient::muzzle() const { return transform_point(camera(), kMuzzleInView); }

RenderFrame GameClient::frame(float width, float height) const {
  RenderFrame f;
  set_scene(f);
  f.boxes = level_boxes_;
  const ClientMatch& m = host_.match();
  const bool playing = m.state() == ClientMatch::State::Playing;
  if (playing)
    for (std::size_t s = 0; s < m.seats(); ++s)
      if (auto o = m.other(s)) add_player(f, s, o->pos, o->yaw, o->boosting, o->selected);
  if (m.pickup() && level_.plasma) {
    const auto& p = *level_.plasma;
    launcher(f, translation(p[0] * 0.01f, p[1] * 0.01f + 0.85f, p[2] * 0.01f) *
                    rotation_y(static_cast<float>(now_ % 4'000'000) * (kPi / 2'000'000)) * scaling(2, 2, 2));
  }
  for (const auto& b : visible_bolts_)
    f.boxes.push_back({translation(b.pos[0], b.pos[1], b.pos[2]) * scaling(0.22f, 0.22f, 0.22f), rgb(0x50ffde), 1});
  f.eye = eye();
  const float aspect = width / std::max(1.0f, height);
  constexpr float kDeg = kPi / 180.0f;
  f.view_proj = perspective(config_.fov_y_degrees * kDeg, aspect, 0.05f, 500.0f) * view_matrix(f.eye, yaw_, pitch_);

  // Shots: bright lines that fade in a few frames.
  for (const Tracer& t : tracers_) {
    const float a = fade(now_ - t.at, kTracerLife);
    if (a > 0) f.boxes.push_back(tracer_beam(t.from, t.to, a, t.own));
  }
  Overlay o(f.overlay, width, height);
  if (playing && !m.down()) {
    const bool flash = fade(now_ - muzzle_at_, kMuzzleLife) > 0;
    if (selected_ == Slot::Plasma) {
      launcher(f, camera() * translation(0.19f, -0.18f, -0.54f));
      if (flash)
        f.boxes.push_back({camera() * translation(0.19f, -0.18f, -0.85f) * scaling(0.2f, 0.2f, 0.2f), rgb(0xaaffee), 1});
    } else add_view_rifle(f, camera(), flash);
    crosshair(o, 0.85f);
    const float ma = fade(now_ - marker_at_, kMarkerLife);
    if (ma > 0) hit_marker(o, ma, marker_head_);
  }
  const float hurt = fade(now_ - hurt_at_, kHurtLife);
  if (hurt > 0) o.fill({0.8f, 0.05f, 0.05f, 0.30f * hurt});
  if (playing && m.down()) o.fill({0.02f, 0.02f, 0.05f, 0.5f});
  if (playing) health_bar(o, m.health());
  if (playing && !m.down()) fuel_bar(o, m.own().fuel);
  return f;
}

namespace {

std::string clock_text(double seconds) {
  const int s = std::max(0, static_cast<int>(std::ceil(seconds)));
  char buf[16];
  std::snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
  return buf;
}

// "You", "Blue", "You and Blue", "Blue, Green and You".
std::string names(const std::vector<std::size_t>& seats, std::size_t me) {
  std::string out;
  for (std::size_t i = 0; i < seats.size(); ++i) {
    if (i > 0) out += i + 1 == seats.size() ? " and " : ", ";
    out += seats[i] == me ? "You" : seat_name(seats[i]);
  }
  return out;
}

}  // namespace

Hud GameClient::hud() const {
  Hud h;
  for (const auto& l : feed_) h.feed.push_back(l.text);
  const ClientMatch& m = host_.match();
  if (m.state() != ClientMatch::State::Playing) return h;
  const auto& rows = m.scores();
  const std::size_t me = m.seat();
  const double left = static_cast<double>(static_cast<std::int32_t>(m.phase_end() - m.server_step())) / kStepsPerSecond;
  const bool ended = m.phase() == MatchPhase::Ended;

  if (m.phase() == MatchPhase::Waiting) {
    h.corner = "Waiting for another player";
  } else if (m.phase() == MatchPhase::Playing && me < rows.size()) {
    const auto order = standings(rows);
    const int mine = rows[me].kills;
    const int best = order.empty() ? 0 : rows[order.front()].kills;
    char buf[96];
    const std::string limit = m.score_limit() ? " of " + std::to_string(m.score_limit()) : "";
    const bool tied = std::any_of(order.begin(), order.end(),
                                  [&](std::size_t s) { return s != me && rows[s].kills == mine; });
    if (mine >= best)
      std::snprintf(buf, sizeof buf, "You %d%s, %s", mine, limit.c_str(), tied ? "tied for the lead" : "leading");
    else
      std::snprintf(buf, sizeof buf, "You %d  |  Leader %d%s", mine, best, limit.c_str());
    h.corner = buf;
    if (m.phase_end() != 0) h.corner += "  |  " + clock_text(left);
  }

  if (!ended && !m.down() && m.owns(Slot::Plasma))
    h.corner += selected_ == Slot::Plasma ? "\n1 Rifle   [2 Plasma]" : "\n[1 Rifle]   2 Plasma";
  if (ended) {
    const auto w = winners(rows);
    std::string head;
    if (w.empty()) head = "Match over";
    else if (w.size() == 1) head = w[0] == me ? "You win!" : seat_name(w[0]) + " wins";
    else head = "Draw: " + names(w, me);
    const std::string secs = std::to_string(std::max(0, static_cast<int>(std::ceil(left))));
    h.centre = head + (m.single_match() ? "\nBack to the lobby in " : "\nNext match in ") + secs + " s";
  } else if (m.down()) {
    char buf[96];
    const double secs = static_cast<double>(m.respawn_in()) / kStepsPerSecond;
    if (downed_by_)
      std::snprintf(buf, sizeof buf, "Taken down by %s. Back in %.1f s", seat_name(*downed_by_).c_str(), secs);
    else
      std::snprintf(buf, sizeof buf, "Taken down. Back in %.1f s", secs);
    h.centre = buf;
  }

  if (ended || show_board_) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "%-16s %10s %10s", "Player", "Take-downs", "Times down");
    h.board.push_back(buf);
    for (std::size_t s : standings(rows)) {
      std::string name = seat_name(s);
      if (s == me) name += " (you)";
      else if (rows[s].bot) name += " (bot)";
      std::snprintf(buf, sizeof buf, "%-16s %10d %10d", name.c_str(), rows[s].kills, rows[s].deaths);
      h.board.push_back(buf);
    }
  }
  return h;
}

bool GameClient::over() const {
  const ClientHost& h = host_;
  using TS = npk::transport::Client::State;
  const auto ts = h.transport().state();
  return h.match().single_match() && h.match().phase() == MatchPhase::Ended && (ts == TS::Closed || ts == TS::Failed);
}

bool GameClient::lost() const {
  if (over()) return false;
  const ClientHost& h = host_;
  using TS = npk::transport::Client::State;
  const auto ts = h.transport().state();
  const auto ms = h.match().state();
  return ms == ClientMatch::State::Refused || ms == ClientMatch::State::Failed || ts == TS::Failed ||
         ts == TS::Closed;
}

std::string GameClient::status() const {
  const ClientHost& h = host_;
  using TS = npk::transport::Client::State;
  const auto ms = h.match().state();
  char buf[160];
  if (ms == ClientMatch::State::Refused) {
    const auto why = h.match().refused();
    const char* text = why == RefuseReason::Token     ? "wrong match token"
                       : why == RefuseReason::Full    ? "the match is full"
                       : why == RefuseReason::Version ? "a different game version"
                                                      : "refused";
    std::snprintf(buf, sizeof buf, "Not let in: %s", text);
    return buf;
  }
  if (ms == ClientMatch::State::Failed) return "Not let in: the server has a different level";
  if (h.transport().state() == TS::Failed) return "Could not reach " + server_text_;
  if (over()) return "Match over";
  if (h.transport().state() == TS::Closed) return "Connection to " + server_text_ + " lost";
  if (ms == ClientMatch::State::Playing) {
    const auto rtt = h.transport().rtt();
    std::snprintf(buf, sizeof buf, "Playing on %s as %s, health %d, round trip %.0f ms", server_text_.c_str(),
                  seat_name(h.match().seat()).c_str(), h.match().health(),
                  rtt ? static_cast<double>(rtt->srtt()) / 1000.0 : 0.0);
    return buf;
  }
  return "Connecting to " + server_text_ + "...";
}

}  // namespace cosmic_frontier::client
