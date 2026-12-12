#include "cosmic_frontier/client/game_client.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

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
    i.color = rgb(b.rgb, b.solid ? 1.0f : 0.5f);
    out.push_back(i);
  }
  return out;
}

GameClient::GameClient(const Level& level, npk::transport::Link& link, const npk::transport::Address& server,
                       const Token& token, const GameClientConfig& config)
    : level_(level), config_(config), host_(link, server, level, token), level_boxes_(level_boxes(level)),
      server_text_(server.to_string()) {}

Input GameClient::sample(const PlayerState&) const {
  Input in;
  if (held_[kKeyForward]) in.buttons |= kForward;
  if (held_[kKeyBack]) in.buttons |= kBack;
  if (held_[kKeyLeft]) in.buttons |= kLeft;
  if (held_[kKeyRight]) in.buttons |= kRight;
  if (held_[kKeyJump]) in.buttons |= kJump;
  float turns = yaw_ / (2 * kPi);
  turns -= std::floor(turns);
  in.yaw = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(turns * kYawUnitsPerTurn)) & 0xffff);
  in.pitch = static_cast<std::int16_t>(
      std::clamp<long>(std::lround(pitch_ / (kPi / 2) * kPitchLimit), -kPitchLimit, kPitchLimit));
  return in;
}

void GameClient::update(Micros now, const InputFrame& input) {
  held_ = input.held;
  auto& m = host_.match();
  if (m.state() == ClientMatch::State::Playing && !aim_set_) {
    yaw_ = yaw_radians(m.own().yaw);  // start facing where the spawn point faces
    aim_set_ = true;
  }
  yaw_ -= input.mouse_dx * config_.sensitivity;
  pitch_ = std::clamp(pitch_ - input.mouse_dy * config_.sensitivity, -kMaxPitch, kMaxPitch);
  host_.update(now, [this](const PlayerState& self) { return sample(self); });
}

namespace {

void set_scene(RenderFrame& f) {
  f.sky = {0.035f, 0.045f, 0.08f};
  f.fog_density = 0.012f;
  const float l = std::sqrt(0.4f * 0.4f + 1.0f + 0.3f * 0.3f);
  f.light_dir = {-0.4f / l, -1.0f / l, -0.3f / l};
}

void add_player(RenderFrame& f, std::size_t seat, const float pos[3], std::uint16_t yaw_units) {
  const Mat4 body = translation(pos[0], pos[1], pos[2]) * rotation_y(yaw_radians(yaw_units));
  f.capsules.push_back({body, rgb(kSeatColours[seat % 8])});
  // A dark visor on the front of the head, so others can see where you face.
  f.boxes.push_back({body * translation(0, 1.52f, -0.30f) * scaling(0.48f, 0.16f, 0.22f), rgb(0x10161e)});
}

}  // namespace

RenderFrame level_preview(const Level& level, std::size_t spawn, float aspect) {
  RenderFrame f;
  set_scene(f);
  f.boxes = level_boxes(level);
  const auto& sp = level.spawns.at(spawn % level.spawns.size());
  const float yaw = static_cast<float>(sp.yaw) * kPi / 180.0f;
  const float feet[3] = {sp.pos[0] * 0.01f - 4 * std::sin(yaw), sp.pos[1] * 0.01f, sp.pos[2] * 0.01f - 4 * std::cos(yaw)};
  add_player(f, 1, feet, static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround((yaw + kPi) / (2 * kPi) * kYawUnitsPerTurn)) & 0xffff));
  f.eye = {sp.pos[0] * 0.01f, sp.pos[1] * 0.01f + kEyeHeight, sp.pos[2] * 0.01f};
  f.view_proj = perspective(75.0f * kPi / 180.0f, aspect, 0.05f, 500.0f) * view_matrix(f.eye, yaw, -0.08f);
  return f;
}

RenderFrame GameClient::frame(float aspect) const {
  RenderFrame f;
  set_scene(f);
  f.boxes = level_boxes_;

  const ClientMatch& m = host_.match();
  std::array<float, 3> feet{0, 0, 0};
  if (m.state() == ClientMatch::State::Playing) {
    const PlayerState& a = m.own_previous();
    const PlayerState& b = m.own();
    const auto t = static_cast<float>(m.step_fraction());
    for (int i = 0; i < 3; ++i) feet[static_cast<std::size_t>(i)] = a.pos[i] + (b.pos[i] - a.pos[i]) * t;
    for (std::size_t s = 0; s < m.seats(); ++s) {
      auto o = m.other(s);
      if (o) add_player(f, s, o->pos, o->yaw);
    }
  } else if (!level_.spawns.empty()) {
    const auto& sp = level_.spawns[0];
    feet = {sp.pos[0] * 0.01f, sp.pos[1] * 0.01f, sp.pos[2] * 0.01f};
  }
  f.eye = {feet[0], feet[1] + kEyeHeight, feet[2]};
  constexpr float kDeg = kPi / 180.0f;
  f.view_proj = perspective(config_.fov_y_degrees * kDeg, aspect, 0.05f, 500.0f) * view_matrix(f.eye, yaw_, pitch_);
  return f;
}

bool GameClient::lost() const {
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
  if (h.transport().state() == TS::Closed) return "Connection to " + server_text_ + " lost";
  if (ms == ClientMatch::State::Playing) {
    const auto rtt = h.transport().rtt();
    std::snprintf(buf, sizeof buf, "Playing on %s, seat %zu, round trip %.0f ms", server_text_.c_str(),
                  h.match().seat() + 1, rtt ? static_cast<double>(rtt->srtt()) / 1000.0 : 0.0);
    return buf;
  }
  return "Connecting to " + server_text_ + "...";
}

}  // namespace cosmic_frontier::client
