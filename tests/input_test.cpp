#include "check.hpp"
#include "cosmic_frontier/input.hpp"

using namespace cosmic_frontier;

int main() {
  Input in{static_cast<std::uint8_t>(kForward | kJump), 54321, -12345};
  auto bytes = encode(in);
  auto back = decode(bytes);
  CHECK(back.has_value());
  CHECK(back && *back == in);

  for (std::int16_t pitch : {kPitchLimit, static_cast<std::int16_t>(-kPitchLimit), std::int16_t{0}}) {
    Input p{0, 0, pitch};
    CHECK(decode(encode(p)) == p);
  }
  Input over{0, 0, static_cast<std::int16_t>(kPitchLimit + 1)};
  CHECK(!decode(encode(over)));
  Input under{0, 0, static_cast<std::int16_t>(-kPitchLimit - 1)};
  CHECK(!decode(encode(under)));

  std::uint8_t short_buf[4] = {};
  CHECK(!decode(short_buf));
  std::uint8_t long_buf[6] = {};
  CHECK(!decode(long_buf));
  return finish("input");
}
