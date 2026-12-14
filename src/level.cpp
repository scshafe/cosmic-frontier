#include "cosmic_frontier/level.hpp"

#include <charconv>
#include <fstream>
#include <iterator>
#include <optional>

namespace cosmic_frontier {
namespace {

std::vector<std::string_view> split(std::string_view line) {
  std::vector<std::string_view> out;
  std::size_t i = 0;
  while (i < line.size()) {
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    std::size_t j = i;
    while (j < line.size() && line[j] != ' ' && line[j] != '\t') ++j;
    if (j > i) out.push_back(line.substr(i, j - i));
    i = j;
  }
  return out;
}

std::optional<std::int32_t> integer(std::string_view s, std::int32_t lo, std::int32_t hi) {
  std::int32_t v = 0;
  const char* end = s.data() + s.size();
  auto [p, ec] = std::from_chars(s.data(), end, v);
  if (ec != std::errc() || p != end || v < lo || v > hi) return std::nullopt;
  return v;
}

std::optional<std::uint32_t> colour(std::string_view s) {
  if (s.size() != 6) return std::nullopt;
  std::uint32_t v = 0;
  const char* end = s.data() + s.size();
  auto [p, ec] = std::from_chars(s.data(), end, v, 16);
  if (ec != std::errc() || p != end) return std::nullopt;
  return v;
}

}  // namespace

std::variant<Level, LevelError> parse_level(std::string_view text) {
  if (text.size() > kMaxLevelBytes) return LevelError{0, "file is larger than 1 MiB"};
  Level level;
  bool have_format = false;
  std::size_t line_no = 0;
  std::size_t pos = 0;
  while (pos < text.size()) {
    std::size_t nl = text.find('\n', pos);
    if (nl == std::string_view::npos) nl = text.size();
    std::string_view line = text.substr(pos, nl - pos);
    pos = nl + 1;
    ++line_no;
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    auto err = [&](std::string m) { return LevelError{line_no, std::move(m)}; };
    if (line.size() > kMaxLineBytes) return err("line longer than 256 bytes");
    for (char c : line)
      if ((c < 0x20 || c > 0x7e) && c != '\t') return err("only printable ASCII is allowed");
    auto t = split(line);
    if (t.empty() || t[0].front() == '#') continue;

    if (t[0] == "format") {
      if (have_format) return err("format given twice");
      if (t.size() != 2 || t[1] != "1") return err("expected `format 1`");
      have_format = true;
      continue;
    }
    if (!have_format) return err("the first entry must be `format 1`");

    if (t[0] == "name") {
      if (!level.name.empty()) return err("name given twice");
      std::string_view rest = line.substr(line.find("name") + 4);
      while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
      while (!rest.empty() && (rest.back() == ' ' || rest.back() == '\t')) rest.remove_suffix(1);
      if (rest.empty() || rest.size() > kMaxNameBytes) return err("name must be 1 to 64 characters");
      level.name = std::string(rest);
    } else if (t[0] == "box") {
      if (t.size() != 11 && t.size() != 12) return err("box takes 10 values and an optional `ghost`");
      if (level.boxes.size() == kMaxBoxes) return err("more than 4096 boxes");
      LevelBox b;
      for (int i = 0; i < 3; ++i) {
        auto c = integer(t[1 + i], -kMaxCoordCm, kMaxCoordCm);
        if (!c) return err("box centre must be integers within 100000 cm");
        b.centre[i] = *c;
        auto s = integer(t[4 + i], 1, kMaxSizeCm);
        if (!s) return err("box size must be integers from 1 to 200000 cm");
        b.size[i] = *s;
      }
      std::int16_t* angles[3] = {&b.yaw, &b.pitch, &b.roll};
      for (int i = 0; i < 3; ++i) {
        auto a = integer(t[7 + i], -kMaxAngleDeg, kMaxAngleDeg);
        if (!a) return err("box angles must be whole degrees from -360 to 360");
        *angles[i] = static_cast<std::int16_t>(*a);
      }
      auto rgb = colour(t[10]);
      if (!rgb) return err("box colour must be six hex digits");
      b.rgb = *rgb;
      if (t.size() == 12) {
        if (t[11] != "ghost") return err("unknown box flag");
        b.solid = false;
      }
      level.boxes.push_back(b);
    } else if (t[0] == "spawn") {
      if (t.size() != 5) return err("spawn takes 4 values");
      if (level.spawns.size() == kMaxSpawns) return err("more than 64 spawns");
      LevelSpawn s;
      for (int i = 0; i < 3; ++i) {
        auto c = integer(t[1 + i], -kMaxCoordCm, kMaxCoordCm);
        if (!c) return err("spawn position must be integers within 100000 cm");
        s.pos[i] = *c;
      }
      auto a = integer(t[4], -kMaxAngleDeg, kMaxAngleDeg);
      if (!a) return err("spawn yaw must be whole degrees from -360 to 360");
      s.yaw = static_cast<std::int16_t>(*a);
      level.spawns.push_back(s);
    } else if (t[0] == "plasma") {
      if (level.plasma || t.size() != 4) return err("expected one plasma position with 3 values");
      auto& point = level.plasma.emplace();
      for (int i = 0; i < 3; ++i) {
        auto c = integer(t[i + 1], -kMaxCoordCm, kMaxCoordCm);
        if (!c) return err("plasma position must be integers within 100000 cm");
        point[i] = *c;
      }
    } else {
      return err("unknown entry `" + std::string(t[0]) + "`");
    }
  }
  if (!have_format) return LevelError{0, "missing `format 1`"};
  if (level.name.empty()) return LevelError{0, "missing name"};
  if (level.spawns.empty()) return LevelError{0, "no spawn points"};
  return level;
}

std::uint64_t level_hash(const Level& level) {
  std::uint64_t h = 14695981039346656037ull;
  auto mix = [&h](std::int64_t v) {
    for (int i = 0; i < 8; ++i) {
      h ^= static_cast<std::uint8_t>(static_cast<std::uint64_t>(v) >> (8 * i));
      h *= 1099511628211ull;
    }
  };
  for (char c : level.name) mix(static_cast<unsigned char>(c));
  mix(static_cast<std::int64_t>(level.boxes.size()));
  for (const LevelBox& b : level.boxes) {
    for (int i = 0; i < 3; ++i) mix(b.centre[i]), mix(b.size[i]);
    mix(b.yaw), mix(b.pitch), mix(b.roll), mix(b.rgb), mix(b.solid);
  }
  mix(static_cast<std::int64_t>(level.spawns.size()));
  for (const LevelSpawn& s : level.spawns) {
    for (int i = 0; i < 3; ++i) mix(s.pos[i]);
    mix(s.yaw);
  }
  if (level.plasma)
    for (auto c : *level.plasma) mix(c);
  return h;
}

std::variant<Level, LevelError> load_level(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return LevelError{0, "cannot open " + path};
  std::string text;
  char buf[4096];
  while (f.read(buf, sizeof buf) || f.gcount() > 0) {
    text.append(buf, static_cast<std::size_t>(f.gcount()));
    if (text.size() > kMaxLevelBytes) return LevelError{0, "file is larger than 1 MiB"};
  }
  return parse_level(text);
}

}  // namespace cosmic_frontier
