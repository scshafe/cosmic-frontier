// The skeleton's one test: the library links and reports its version.
#include <cstdio>
#include <cstring>

#include "cosmic_frontier/version.hpp"

int main() {
  if (std::strcmp(cosmic_frontier::version(), "0.0.1") != 0) {
    std::fprintf(stderr, "unexpected version %s\n", cosmic_frontier::version());
    return 1;
  }
  return 0;
}
