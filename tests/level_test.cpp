#include <string>

#include "check.hpp"
#include "cosmic_frontier/level.hpp"

using namespace cosmic_frontier;

namespace {
std::size_t error_line(std::string_view text) {
  auto r = parse_level(text);
  auto* e = std::get_if<LevelError>(&r);
  return e ? e->line : static_cast<std::size_t>(-1);
}
bool ok(std::string_view text) { return std::holds_alternative<Level>(parse_level(text)); }
const char* kHead = "format 1\nname T\nspawn 0 0 0 0\n";
}  // namespace

int main() {
  Level box = must_load(CF_LEVELS_DIR "/box.level");
  CHECK(box.name == "Box Room");
  CHECK(box.boxes.size() == 14);
  CHECK(box.spawns.size() == 8);
  CHECK(box.plasma && (*box.plasma)[1] == 150);
  auto moved = box;
  if (moved.plasma) ++(*moved.plasma)[2];
  CHECK(level_hash(moved) != level_hash(box));
  CHECK(error_line(std::string(kHead) + "plasma 0 0\n") == 4);
  CHECK(error_line(std::string(kHead) + "plasma 0 -100001 0\n") == 4);
  CHECK(error_line(std::string(kHead) + "plasma 1 2 3\nplasma 2 3 4\n") == 5);
  CHECK(box.boxes[0].size[0] == 4100 && box.boxes[0].centre[1] == -50 && box.boxes[0].rgb == 0x5a6270);
  CHECK(box.boxes[6].roll == 20);

  Level l = must_parse("# c\r\nformat 1\r\nname  Two Words  \r\nbox 1 -2 3 4 5 6 -7 8 -9 ABCDEF ghost\r\nspawn 1 2 3 -90\r\n");
  CHECK(l.name == "Two Words");
  CHECK(l.boxes.size() == 1 && !l.boxes[0].solid && l.boxes[0].rgb == 0xabcdef);
  CHECK(l.boxes[0].centre[1] == -2 && l.boxes[0].pitch == 8 && l.boxes[0].roll == -9);
  CHECK(l.spawns.size() == 1 && l.spawns[0].yaw == -90);

  CHECK(error_line("name T\n") == 1);                                    // format first
  CHECK(error_line("format 2\n") == 1);
  CHECK(error_line("format 1\nformat 1\n") == 2);
  CHECK(error_line("format 1\nspawn 0 0 0 0\n") == 0);                   // no name
  CHECK(error_line("format 1\nname T\n") == 0);                          // no spawn
  CHECK(error_line(std::string(kHead) + "wall 1 2 3\n") == 4);
  CHECK(error_line(std::string(kHead) + "box 0 0 0 1 1 1 0 0 0 12345\n") == 4);    // colour
  CHECK(error_line(std::string(kHead) + "box 0 0 0 1 1 1 0 0 0 12345g\n") == 4);
  CHECK(error_line(std::string(kHead) + "box 0 0 0 0 1 1 0 0 0 123456\n") == 4);   // zero size
  CHECK(error_line(std::string(kHead) + "box 100001 0 0 1 1 1 0 0 0 123456\n") == 4);
  CHECK(error_line(std::string(kHead) + "box 0 0 0 1 1 1 361 0 0 123456\n") == 4);
  CHECK(error_line(std::string(kHead) + "box 0 0 0 1 1 1 0 0 0 123456 solid\n") == 4);
  CHECK(error_line(std::string(kHead) + "box 0 0 0 1 1 1 0 0 123456\n") == 4);     // too few
  CHECK(error_line(std::string(kHead) + "box 0 0 0 1.5 1 1 0 0 0 123456\n") == 4); // not an integer
  CHECK(error_line(std::string(kHead) + "box +1 0 0 1 1 1 0 0 0 123456\n") == 4);
  CHECK(error_line(std::string(kHead) + "spawn 0 0 0\n") == 4);
  CHECK(error_line(std::string(kHead) + "name U\n") == 4);
  CHECK(error_line(std::string(kHead) + std::string(300, 'x') + "\n") == 4);
  CHECK(error_line(std::string(kHead) + "name \xc3\xa9\n") == 4);
  CHECK(error_line("format 1\nname " + std::string(65, 'n') + "\n") == 2);
  CHECK(ok("format 1\nname " + std::string(64, 'n') + "\nspawn 0 0 0 0"));  // no final newline

  std::string many(kHead);
  for (std::size_t i = 0; i < kMaxSpawns; ++i) many += "spawn 0 0 0 0\n";
  CHECK(error_line(many) == 3 + kMaxSpawns);

  CHECK(std::holds_alternative<LevelError>(load_level(CF_LEVELS_DIR "/no-such.level")));
  return finish("level");
}
