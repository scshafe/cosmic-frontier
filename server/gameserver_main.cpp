// cf_gameserver: cosmic-frontier's matches behind netplay-kit's game server
// and lobby (docs/design.md, milestone 5; include/cosmic_frontier/hosted.hpp).
// Everything is configured as netplay-kit's game server is, from the
// environment (npk/gameserver/main.hpp: NPK_CONTROL_SECRET, NPK_UDP_PORT,
// NPK_LOBBY, NPK_ADVERTISE_UDP, NPK_MAX_SEATS, ...), plus:
//   CF_LEVEL   the level file, default levels/box.level
// cf_server, the one long match with a shared token, stays for trying the
// game without a lobby.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <variant>

#include <npk/gameserver/main.hpp>

#include "cosmic_frontier/hosted.hpp"
#include "cosmic_frontier/version.hpp"

int main() {
  using namespace cosmic_frontier;
  const char* env = std::getenv("CF_LEVEL");
  const std::string path = env && *env ? env : "levels/box.level";
  auto loaded = load_level(path);
  if (auto* e = std::get_if<LevelError>(&loaded)) {
    std::fprintf(stderr, "cf_gameserver: %s, line %zu: %s\n", path.c_str(), e->line, e->message.c_str());
    return 2;
  }
  const Level level = std::get<Level>(loaded);
  std::printf("cf_gameserver %s: level \"%s\"\n", version(), level.name.c_str());
  std::fflush(stdout);
  return npk::gameserver::run(match_factory(level));
}
