// Server time per step for N wander bots in the box room (docs/design.md,
// "Efficiency budgets"). Not a test: timing on shared machines is noisy.
//   ./build/cf_step_bench [players...]   (default: 8 64)
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "check.hpp"
#include "cosmic_frontier/bot.hpp"
#include "cosmic_frontier/world.hpp"

int main(int argc, char** argv) {
  using namespace cosmic_frontier;
  const Level box = must_load(CF_LEVELS_DIR "/box.level");
  std::vector<std::size_t> counts;
  for (int i = 1; i < argc; ++i) counts.push_back(static_cast<std::size_t>(std::atoi(argv[i])));
  if (counts.empty()) counts = {8, 64};
  for (std::size_t n : counts) {
    World world(box, n);
    std::vector<WanderBot> bots;
    for (std::size_t i = 0; i < n; ++i) bots.emplace_back(7 + i, box);
    std::vector<Input> inputs(n);
    std::vector<double> us;
    for (int step = 0; step < 120 + 1800; ++step) {
      for (std::size_t s = 0; s < n; ++s) inputs[s] = bots[s].think(world.player(s));
      auto t0 = std::chrono::steady_clock::now();
      world.step(inputs);
      auto t1 = std::chrono::steady_clock::now();
      if (step >= 120) us.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
    }
    std::sort(us.begin(), us.end());
    std::printf("%3zu players: step median %7.1f us, p99 %7.1f us, max %7.1f us (%zu steps)\n", n,
                us[us.size() / 2], us[us.size() * 99 / 100], us.back(), us.size());
  }
  return 0;
}
