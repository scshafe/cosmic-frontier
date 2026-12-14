#pragma once

// The level format, first version (docs/design.md, "Do not write what
// exists"): a text file listing boxes and spawn points. Every number is an
// integer (centimetres, whole degrees), so parsing is exact everywhere and
// the same file gives the same world on every platform.
//
//   # comment
//   format 1
//   name Box Room
//   box   <x> <y> <z>  <size x> <size y> <size z>  <yaw> <pitch> <roll>  <rrggbb> [ghost]
//   spawn <x> <y> <z>  <yaw>
//   plasma <x> <y> <z>   (optional, floor position in cm)
//
// A box's numbers are its centre and full size in centimetres, then its
// rotation in degrees: yaw about the vertical axis (Y, up), then pitch about
// X, then roll about Z. A `ghost` box is drawn but not solid. Spawn points
// are the feet of a standing player; yaw as for boxes, 0 looks along -Z.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace cosmic_frontier {

struct LevelBox {
  std::int32_t centre[3] = {};
  std::int32_t size[3] = {};
  std::int16_t yaw = 0, pitch = 0, roll = 0;
  std::uint32_t rgb = 0;
  bool solid = true;
};

struct LevelSpawn {
  std::int32_t pos[3] = {};
  std::int16_t yaw = 0;
};

struct Level {
  std::string name;
  std::vector<LevelBox> boxes;
  std::vector<LevelSpawn> spawns;
  std::optional<std::array<std::int32_t, 3>> plasma;
};

// Limits; a file outside them is refused.
inline constexpr std::size_t kMaxLevelBytes = 1 << 20;
inline constexpr std::size_t kMaxLineBytes = 256;
inline constexpr std::size_t kMaxBoxes = 4096;
inline constexpr std::size_t kMaxSpawns = 64;
inline constexpr std::size_t kMaxNameBytes = 64;
inline constexpr std::int32_t kMaxCoordCm = 100'000;  // 1 km from the origin
inline constexpr std::int32_t kMaxSizeCm = 200'000;
inline constexpr std::int32_t kMaxAngleDeg = 360;

struct LevelError {
  std::size_t line = 0;  // 1-based; 0 for the file as a whole
  std::string message;
};

std::variant<Level, LevelError> parse_level(std::string_view text);

// FNV-1a over the parsed level, so a client can check it has the server's.
std::uint64_t level_hash(const Level& level);

// Reads and parses a file.
std::variant<Level, LevelError> load_level(const std::string& path);

}  // namespace cosmic_frontier
