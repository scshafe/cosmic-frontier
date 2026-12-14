#pragma once

// One player's input for one simulation step (docs/design.md, "Network
// protocol"). It is all a client ever sends about the game: buttons held and
// where the player is looking. The server checks it (decode) before use.

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace cosmic_frontier {

// Buttons, one bit each.
enum Button : std::uint8_t {
  kForward = 1u << 0,
  kBack = 1u << 1,
  kLeft = 1u << 2,
  kRight = 1u << 3,
  kJump = 1u << 4,
  kCrouch = 1u << 5,  // reserved: not used yet
  kFire = 1u << 6,    // selected equipment
  kBoost = 1u << 7,   // the jetpack boost (decision 2; world.hpp)
};

// Look direction as integers, so client and server agree exactly.
// yaw: 65536 units a full turn; 0 looks along -Z, increasing turns left
// (counter-clockwise seen from above). pitch: -16384..16384 is -90..+90
// degrees, positive looks up.
inline constexpr std::int32_t kYawUnitsPerTurn = 65536;
inline constexpr std::int16_t kPitchLimit = 16384;

enum class Slot : std::uint8_t { Rifle, Plasma, Count };
inline constexpr int kSlotCount = static_cast<int>(Slot::Count);
constexpr unsigned slot_bit(Slot slot) { return 1u << static_cast<unsigned>(slot); }

struct Input {
  std::uint8_t buttons = 0;
  std::uint16_t yaw = 0;
  std::int16_t pitch = 0;
  // With kFire: how far in the past the other players on this client's
  // screen were, in eighths of a step, behind the step this input is for.
  // The server judges the shot against them there, up to its rewind limit
  // (combat.hpp). Sent only with kFire; the movement code never reads it.
  std::uint8_t view_delay = 0;
  Slot selected = Slot::Rifle;  // requested each step, carried by Inputs like view_delay

  bool held(Button b) const { return (buttons & b) != 0; }
  friend bool operator==(const Input&, const Input&) = default;
};

inline constexpr std::size_t kInputBytes = 5;

// Little-endian: buttons, yaw (2), pitch (2). Movement only: view_delay is
// carried by the Inputs message (protocol.hpp).
std::array<std::uint8_t, kInputBytes> encode(const Input& in);
// Refuses the wrong size and a pitch outside the limit.
std::optional<Input> decode(std::span<const std::uint8_t> bytes);

}  // namespace cosmic_frontier
