#pragma once

// The game as a player's computer runs it, without a window (docs/design.md,
// point 4): it takes what the player did this frame (keys held, mouse
// movement) and gives back what to draw. The macOS app is a thin layer
// around it: it fills an InputFrame from AppKit, and draws a RenderFrame with
// Metal. Another platform would do the same with its own window and GPU.
//
// Aim is the player's own: mouse movement turns the camera at once, every
// frame, and the server is sent the aim with each step's input.

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cosmic_frontier/client/math.hpp"
#include "cosmic_frontier/host.hpp"

namespace cosmic_frontier::client {

enum Key : std::uint8_t { kKeyForward, kKeyBack, kKeyLeft, kKeyRight, kKeyJump, kKeyCount };

struct InputFrame {
  float mouse_dx = 0;  // points moved since the last frame; right is positive
  float mouse_dy = 0;  // down is positive
  std::array<bool, kKeyCount> held{};
};

struct Instance {
  Mat4 model;
  std::array<float, 4> color{};
};

struct RenderFrame {
  Mat4 view_proj;
  std::array<float, 3> eye{};
  std::array<float, 3> light_dir{};  // the direction light travels, normalised
  std::array<float, 3> sky{};
  float fog_density = 0;
  std::vector<Instance> boxes;     // the unit cube, centred on the origin
  std::vector<Instance> capsules;  // the player capsule, feet at the origin
};

// Meshes: interleaved position (3 floats) and normal (3 floats), and
// triangle indices.
struct Mesh {
  std::vector<float> vertices;
  std::vector<std::uint16_t> indices;
};
Mesh cube_mesh();
Mesh capsule_mesh(int segments = 16, int rings = 6);

// The level's boxes as instances of the unit cube.
std::vector<Instance> level_boxes(const Level& level);

// The level seen from a spawn point, with one player standing 4 m ahead: the
// app's render check, and a backdrop while connecting.
RenderFrame level_preview(const Level& level, std::size_t spawn, float aspect);

struct GameClientConfig {
  float sensitivity = 0.0022f;  // radians per point of mouse movement
  float fov_y_degrees = 75.0f;
};

class GameClient {
 public:
  GameClient(const Level& level, npk::transport::Link& link, const npk::transport::Address& server,
             const Token& token, const GameClientConfig& config = {});

  void update(Micros now, const InputFrame& input);
  RenderFrame frame(float aspect) const;

  // One line for the title bar: connecting, playing (seat, round trip), or
  // why not.
  std::string status() const;
  bool lost() const;  // refused, failed, or the connection is gone

  float yaw() const { return yaw_; }
  float pitch() const { return pitch_; }
  const ClientMatch& match() const { return host_.match(); }

 private:
  Input sample(const PlayerState& self) const;

  Level level_;
  GameClientConfig config_;
  ClientHost host_;
  std::vector<Instance> level_boxes_;
  std::array<bool, kKeyCount> held_{};
  float yaw_ = 0, pitch_ = 0;
  bool aim_set_ = false;
  std::string server_text_;
};

}  // namespace cosmic_frontier::client
