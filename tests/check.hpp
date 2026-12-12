#pragma once
// The tests' one assertion: report and count, so a test prints every failure.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <variant>

#include "cosmic_frontier/level.hpp"

inline int g_failures = 0;
#define CHECK(cond)                                                       \
  do {                                                                    \
    if (!(cond)) {                                                        \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                                       \
    }                                                                     \
  } while (0)

inline cosmic_frontier::Level must_parse(std::string_view text) {
  auto r = cosmic_frontier::parse_level(text);
  if (auto* e = std::get_if<cosmic_frontier::LevelError>(&r)) {
    std::fprintf(stderr, "level error, line %zu: %s\n", e->line, e->message.c_str());
    std::exit(2);
  }
  return std::get<cosmic_frontier::Level>(r);
}

inline cosmic_frontier::Level must_load(const std::string& path) {
  auto r = cosmic_frontier::load_level(path);
  if (auto* e = std::get_if<cosmic_frontier::LevelError>(&r)) {
    std::fprintf(stderr, "%s, line %zu: %s\n", path.c_str(), e->line, e->message.c_str());
    std::exit(2);
  }
  return std::get<cosmic_frontier::Level>(r);
}

inline int finish(const char* name) {
  if (g_failures) std::fprintf(stderr, "%s: %d failure(s)\n", name, g_failures);
  return g_failures ? 1 : 0;
}
