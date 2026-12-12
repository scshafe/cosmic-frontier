#include "cosmic_frontier/input.hpp"

namespace cosmic_frontier {

std::array<std::uint8_t, kInputBytes> encode(const Input& in) {
  const auto pitch = static_cast<std::uint16_t>(in.pitch);
  return {in.buttons,
          static_cast<std::uint8_t>(in.yaw & 0xff), static_cast<std::uint8_t>(in.yaw >> 8),
          static_cast<std::uint8_t>(pitch & 0xff), static_cast<std::uint8_t>(pitch >> 8)};
}

std::optional<Input> decode(std::span<const std::uint8_t> bytes) {
  if (bytes.size() != kInputBytes) return std::nullopt;
  Input in;
  in.buttons = bytes[0];
  in.yaw = static_cast<std::uint16_t>(bytes[1] | (bytes[2] << 8));
  in.pitch = static_cast<std::int16_t>(static_cast<std::uint16_t>(bytes[3] | (bytes[4] << 8)));
  if (in.pitch < -kPitchLimit || in.pitch > kPitchLimit) return std::nullopt;
  return in;
}

}  // namespace cosmic_frontier
