// Eight wander bots in the box room for a minute: they keep moving between
// spawn points, stay inside the room, and nobody gets stuck for good.
#include "check.hpp"
#include "cosmic_frontier/bot.hpp"
#include "cosmic_frontier/world.hpp"

int main() {
  using namespace cosmic_frontier;
  const Level box = must_load(CF_LEVELS_DIR "/box.level");
  World world(box, 8);
  std::vector<WanderBot> bots;
  for (std::uint64_t i = 0; i < 8; ++i) bots.emplace_back(42 + i, box);
  std::vector<Input> inputs(8);
  for (int step = 0; step < 60 * kStepsPerSecond; ++step) {
    for (std::size_t s = 0; s < 8; ++s) inputs[s] = bots[s].think(world.player(s));
    world.step(inputs);
    for (std::size_t s = 0; s < 8; ++s) {
      const auto& p = world.player(s);
      CHECK(p.pos[1] > -0.1f && p.pos[1] < 5.0f);
      CHECK(p.pos[0] > -20.0f && p.pos[0] < 20.0f && p.pos[2] > -20.0f && p.pos[2] < 20.0f);
    }
    if (g_failures) break;
  }
  for (std::size_t s = 0; s < 8; ++s) {
    if (bots[s].targets_reached() < 3)
      std::fprintf(stderr, "bot %zu reached only %u targets\n", s, bots[s].targets_reached());
    CHECK(bots[s].targets_reached() >= 3);
  }
  return finish("bot");
}
