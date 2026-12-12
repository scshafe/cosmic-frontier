#pragma once
// A scripted match on the box room: four seats follow fixed input patterns
// and four are wander bots. Used by the golden-hash test.
#include <cstdint>
#include <vector>

#include "cosmic_frontier/bot.hpp"
#include "cosmic_frontier/world.hpp"

inline cosmic_frontier::Input scripted_input(std::size_t seat, std::uint64_t step) {
  using namespace cosmic_frontier;
  Input in;
  const auto s = static_cast<std::uint32_t>(step);
  switch (seat) {
    case 0:  // circles: walks forward and turns steadily left
      in.buttons = kForward;
      in.yaw = static_cast<std::uint16_t>(s * 300);
      break;
    case 1:  // zigzag with jumps
      in.buttons = static_cast<std::uint8_t>(kForward | ((s / 40) % 2 ? kLeft : kRight) | (s % 90 == 0 ? kJump : 0));
      in.yaw = static_cast<std::uint16_t>(32768 + (s / 120) * 7000);
      break;
    case 2:  // strafes and looks around
      in.buttons = static_cast<std::uint8_t>((s / 60) % 2 ? kLeft : kRight);
      in.yaw = static_cast<std::uint16_t>(s * 97);
      in.pitch = static_cast<std::int16_t>(static_cast<std::int32_t>(s * 211 % 32768) - 16384);
      break;
    default:  // runs back and forth, jumping often
      in.buttons = static_cast<std::uint8_t>(((s / 100) % 2 ? kBack : kForward) | (s % 37 == 0 ? kJump : 0));
      in.yaw = 49152;
      break;
  }
  return in;
}

// Runs `steps` steps and returns the hash every `every` steps.
inline std::vector<std::uint64_t> scripted_run(const cosmic_frontier::Level& level, std::uint64_t steps,
                                               std::uint64_t every) {
  using namespace cosmic_frontier;
  World world(level, 8);
  std::vector<WanderBot> bots;
  for (std::uint64_t i = 0; i < 4; ++i) bots.emplace_back(1000 + i, level);
  std::vector<Input> inputs(8);
  std::vector<std::uint64_t> hashes;
  for (std::uint64_t step = 0; step < steps; ++step) {
    for (std::size_t seat = 0; seat < 4; ++seat) inputs[seat] = scripted_input(seat, step);
    for (std::size_t b = 0; b < 4; ++b) inputs[4 + b] = bots[b].think(world.player(4 + b));
    world.step(inputs);
    if (world.steps() % every == 0) hashes.push_back(world.hash());
  }
  return hashes;
}
