// The same level and inputs give the same state, bit for bit, every run and
// on every platform: the hashes are compared with a file that was written on
// one platform and is checked on Linux (x86_64) and macOS (arm64) in CI.
//
// To rewrite the file after an intended change to movement:
//   CF_UPDATE_GOLDEN=1 ./build/cf_determinism_test
#include <cinttypes>
#include <cstdlib>
#include <fstream>
#include <string>

#include "check.hpp"
#include "scripted.hpp"

int main() {
  using namespace cosmic_frontier;
  const Level box = must_load(CF_LEVELS_DIR "/box.level");
  const std::string golden = CF_GOLDEN_DIR "/box_room_hashes.txt";
  const auto a = scripted_run(box, 1800, 60);
  const auto b = scripted_run(box, 1800, 60);
  CHECK(a == b);
  CHECK(a.size() == 30);

  if (std::getenv("CF_UPDATE_GOLDEN")) {
    std::ofstream out(golden);
    out << "# cf_determinism_test: World::hash() every 60 steps of tests/scripted.hpp on levels/box.level\n";
    for (std::size_t i = 0; i < a.size(); ++i) {
      char line[64];
      std::snprintf(line, sizeof line, "%zu %016" PRIx64 "\n", (i + 1) * 60, a[i]);
      out << line;
    }
    std::fprintf(stderr, "wrote %s\n", golden.c_str());
    return finish("determinism");
  }

  std::ifstream in(golden);
  CHECK(in.good());
  std::string line;
  std::size_t i = 0, mismatches = 0;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    unsigned long long step = 0, hash = 0;
    if (std::sscanf(line.c_str(), "%llu %llx", &step, &hash) != 2) {
      CHECK(!"malformed golden line");
      continue;
    }
    if (i < a.size() && (step != (i + 1) * 60 || hash != a[i])) {
      if (mismatches++ == 0)
        std::fprintf(stderr, "first difference at step %llu: golden %016llx, here %016" PRIx64 "\n", step, hash,
                     a[i]);
    }
    ++i;
  }
  CHECK(i == a.size());
  CHECK(mismatches == 0);
  return finish("determinism");
}
