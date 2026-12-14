#pragma once

// The game as a player's computer runs it, without a window (docs/design.md,
// point 4): it takes what the player did this frame (keys held, mouse
// movement, the fire button) and gives back what to draw, what to say on
// screen and what to play. The macOS app is a thin layer around it: it fills
// an InputFrame from AppKit, draws a RenderFrame with Metal, shows the Hud's
// text and plays the SoundCues. Another platform would do the same.
//
// Aim is the player's own: mouse movement turns the camera at once, every
// frame, and the server is sent the aim with each step's input. The player's
// own shots are shown and heard at once (the server still decides what they
// hit: the hit marker waits for its word, so a hit is never shown and then
// taken back).

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cosmic_frontier/client/math.hpp"
#include "cosmic_frontier/client/sounds.hpp"
#include "cosmic_frontier/host.hpp"

namespace cosmic_frontier::client {

enum Key : std::uint8_t { kKeyForward, kKeyBack, kKeyLeft, kKeyRight, kKeyJump, kKeyBoost, kKeyCount };

struct InputFrame {
  float mouse_dx = 0;  // points moved since the last frame; right is positive
  float mouse_dy = 0;  // down is positive
  std::array<bool, kKeyCount> held{};
  bool fire = false;   // the fire button is held
  bool scoreboard = false;  // the scoreboard key (Tab) is held
  std::optional<Slot> select;
};

struct Instance {
  Mat4 model;
  std::array<float, 4> color{};  // rgb; a is unused
  float glow = 0;                // 0: lit by the light; 1: its own colour (tracers, flashes)
};

// The 2D layer over the scene (crosshair, hit marker, health, tints):
// triangles in normalised device coordinates (-1..1, y up), blended by alpha.
struct OverlayVertex {
  float x = 0, y = 0;
  float r = 0, g = 0, b = 0, a = 0;
};

struct RenderFrame {
  Mat4 view_proj;
  std::array<float, 3> eye{};
  std::array<float, 3> light_dir{};  // the direction light travels, normalised
  std::array<float, 3> sky{};
  float fog_density = 0;
  std::vector<Instance> boxes;     // the unit cube, centred on the origin
  std::vector<Instance> capsules;  // the player capsule, feet at the origin
  std::vector<OverlayVertex> overlay;
};

// Text for the screen: the newest take-downs (top left), the score and the
// clock (top right), a line in the middle (while down: by whom and when you
// are back; on the end screen: who won and when the next match begins), and
// the scoreboard (while Tab is held, and on the end screen): a header line
// and a line per player, best first, in columns for a fixed-width font.
struct Hud {
  std::vector<std::string> feed;
  std::string corner;
  std::string centre;
  std::vector<std::string> board;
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

// The level seen from a spawn point, with one player standing 4 m ahead and
// the crosshair and a full health bar over it; with `action`, mid-fight: the
// rifle in view firing (flash and tracer) at that player, who is boosting
// (the jet flame), a hit marker and health at 60. The app's render check draws it. width and height in points.
RenderFrame level_preview(const Level& level, std::size_t spawn, float width, float height, bool action = false);

// A seat's name until players have names (milestone 5): its suit colour.
std::string seat_name(std::size_t seat);

struct GameClientConfig {
  float sensitivity = 0.0022f;  // radians per point of mouse movement
  float fov_y_degrees = 75.0f;
};

class GameClient {
 public:
  GameClient(const Level& level, npk::transport::Link& link, const npk::transport::Address& server,
             const Token& token, const GameClientConfig& config = {});
  // Through the lobby: the seat it gave (its /me answer).
  GameClient(const Level& level, npk::transport::Link& link, const npk::transport::Address& server,
             const LobbySeat& seat, const GameClientConfig& config = {});

  void update(Micros now, const InputFrame& input);
  // The view for a window of width x height points.
  RenderFrame frame(float width, float height) const;
  Hud hud() const;
  // Sounds that started since the last call.
  std::vector<SoundCue> take_sounds();

  // One line for the title bar: connecting, playing (seat, round trip), or
  // why not.
  std::string status() const;
  bool lost() const;  // refused, failed, or the connection is gone
  // A match through the lobby that has ended and let go of the player (the
  // game server closes the connection after the end screen): back to the
  // lobby, not an error.
  bool over() const;

  float yaw() const { return yaw_; }
  float pitch() const { return pitch_; }
  // Points the view (radians): for tests and tools; players use the mouse.
  void set_aim(float yaw, float pitch);
  const ClientMatch& match() const { return host_.match(); }

 private:
  struct Tracer {
    std::array<float, 3> from{}, to{};
    Micros at = 0;
    bool own = false;
  };
  struct FeedLine {
    std::string text;
    Micros at = 0;
  };

  Input sample(const PlayerState& self);
  void own_shot(const PlayerState& self, const Input& in);
  void take_news();
  Mat4 camera() const;  // view space to world
  std::array<float, 3> eye() const;
  std::array<float, 3> muzzle() const;
  void cue(Sound s, const std::array<float, 3>* from = nullptr, float volume = 1.0f);

  Level level_;
  GameClientConfig config_;
  ClientHost host_;
  std::vector<Instance> level_boxes_;
  std::array<bool, kKeyCount> held_{};
  bool fire_ = false;
  Slot selected_ = Slot::Rifle;
  std::vector<Bolt> visible_bolts_;
  float yaw_ = 0, pitch_ = 0;
  bool aim_set_ = false;
  std::string server_text_;

  Micros now_ = 0;
  std::uint32_t next_own_fire_ = 0;  // the first step the rifle is ready, as this client counts
  bool was_down_ = false;
  bool show_board_ = false;
  MatchPhase phase_seen_ = MatchPhase::Waiting;
  std::optional<std::size_t> downed_by_;
  Micros muzzle_at_ = -1'000'000'000, marker_at_ = -1'000'000'000, hurt_at_ = -1'000'000'000;
  bool marker_head_ = false;
  std::vector<Tracer> tracers_;
  std::deque<FeedLine> feed_;
  std::vector<SoundCue> sounds_;
};

}  // namespace cosmic_frontier::client
